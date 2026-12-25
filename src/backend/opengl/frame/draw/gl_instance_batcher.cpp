#include "frame/draw/gl_instance_batcher.h"

#include <algorithm>
#include <optional>
#include <utility>

#include <glm/glm.hpp>

#include "vkm_log/assert.h"
#include "vkm_opengl/core/context.h"
#include "vkm_platform/threading/thread_pool.h"

#include "gl_forward_programs.h"
#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "base/profiler.h"
#include "core/frame/render_objects.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

namespace {

// The key's order: program (the skinned bit and the kind), winding, sides, material, mesh. A pass that binds no material merges the runs of every one-sided material.
constexpr int      SKINNED_BIT      = 63;
constexpr int      KIND_SHIFT       = 61;
constexpr int      MIRRORED_BIT     = 60;
constexpr int      DOUBLE_SIDED_BIT = 59;
constexpr uint32_t MATERIAL_IDS     = 0x07ffffffu;  ///< The material id's bits, under DOUBLE_SIDED_BIT.

// The two bits at KIND_SHIFT: a GLForwardPrograms::Kind's value, or water's.
constexpr uint64_t KIND_WATER = 3;
constexpr uint64_t KIND_MASK  = 3;

uint64_t sortKey(
    const MaterialHandle& material,
    uint64_t kind,
    bool doubleSided,
    const MeshHandle& mesh,
    bool skinned,
    bool mirrored
) {
    VKM_ASSERT(material.id() <= MATERIAL_IDS, "A material id fits the batch key's 27 bits");
    return (static_cast<uint64_t>(skinned) << SKINNED_BIT)
        | (kind << KIND_SHIFT)
        | (static_cast<uint64_t>(mirrored) << MIRRORED_BIT)
        | (static_cast<uint64_t>(doubleSided) << DOUBLE_SIDED_BIT)
        | (static_cast<uint64_t>(material.id() & MATERIAL_IDS) << 32)
        | static_cast<uint64_t>(mesh.id());
}

bool drawsSkinned(const ObjectDraw& draw, const GLMesh* mesh) {
    return draw.skinCount > 0 && mesh && mesh->isSkinned();
}

const MeshHandle& meshOf(const RenderObjects& objects, uint32_t instance, MeshOf meshes) {
    const uint32_t object = instance & INSTANCE_OBJECT_MASK;
    if (meshes == MeshOf::Base) return objects.bases[object];
    return (instance & INSTANCE_FADES_IN) ? objects.fades[object].next : objects.draws[object].mesh;
}

std::pair<uint32_t, uint32_t> eyeInstances(
    uint32_t object,
    const RenderObjects& objects,
    const GLAssetMirror& mirror
) {
    // An instance of the object giving up, or taking, a share of the samples; 0 when no step's worth.
    const auto instanceOf = [object](float share) {
        const float clamped = glm::clamp(share, 0.0f, 1.0f);
        const auto  step    = static_cast<uint32_t>(clamped * static_cast<float>(INSTANCE_FADE_STEPS) + 0.5f);
        return step == 0 ? 0u : object | (std::min(step, INSTANCE_FADE_STEPS - 1) << INSTANCE_OBJECT_BITS);
    };
    const ObjectFade& fade  = objects.fades[object];
    const uint32_t    level = instanceOf(fade.amount);
    if (level == 0) return {object, 0u};
    const uint32_t next = instanceOf(fade.taken);
    if (!fade.next || next == 0) return {level, 0u};
    const ObjectDraw& draw = objects.draws[object];
    const GLMesh* given    = mirror.getMesh(objects.bases[object]);
    const GLMesh* coming   = mirror.getMesh(fade.next);

    const auto reads = [given](const GLMesh* mesh) { return mesh && given && mesh->readsChartsOf(*given); };
    const bool apart = draw.fixed && reads(mirror.getMesh(draw.mesh)) && !reads(coming);
    if (!coming || apart) {
        const uint32_t alone = instanceOf(fade.amount - fade.taken);
        return {alone == 0 ? object : alone, 0u};
    }
    return {level, next | INSTANCE_FADES_IN};
}

// A transform that mirrors reverses every triangle's winding.
bool mirrors(const glm::mat4& model) {
    return glm::determinant(glm::mat3(model)) < 0.0f;
}

} // namespace

bool GLInstanceBatcher::beginBuild(const std::vector<uint32_t>& list) {
    m_draws.clear();
    m_list.clear();
    if (list.empty()) return false;

    m_list.instances().reserve(list.size());
    return true;
}

GLenum turnForMirror(bool mirrored) {
    const GLenum front = Vkm::OpenGL::frontFace();
    if (mirrored) Vkm::OpenGL::setFrontFace(front == GL_CCW ? GL_CW : GL_CCW);
    return front;
}

void GLInstanceBatcher::draw(const InstanceDraw& draw) const {
    const GLenum front = turnForMirror(draw.mirrored);
    m_list.draw(*draw.mesh, draw.first, draw.count);
    Vkm::OpenGL::setFrontFace(front);
}

void GLInstanceBatcher::addRun(const RunKind& kind, uint32_t first, uint32_t count) {
    std::vector<Vkm::OpenGL::DrawElementsIndirectCommand>& commands = m_list.commands();
    const InstanceDraw* last = m_draws.empty() ? nullptr : &m_draws.back();
    const bool joins = last && last->material == kind.material && last->skinned == kind.skinned
        && last->mirrored == kind.mirrored && last->water == kind.water
        && last->mesh->page() == kind.mesh->page();
    if (!joins) {
        const auto firstCommand = static_cast<uint32_t>(commands.size());
        m_draws.push_back(
            {kind.mesh, kind.material, firstCommand, 0, kind.skinned, kind.mirrored, kind.water}
        );
    }
    commands.push_back(kind.mesh->command(count, first));
    ++m_draws.back().count;
}

const std::vector<InstanceDraw>& GLInstanceBatcher::buildGrouped(
    const std::vector<uint32_t>& list,
    const BatchSource& source,
    MeshOf meshes
) {
    if (!beginBuild(list)) return m_draws;
    sortKeys(list, source, meshes);
    addRuns(source, meshes);

    PROFILE_SCOPE("InstanceBatch/Upload");
    m_list.upload(source.stream);
    return m_draws;
}

void GLInstanceBatcher::sortKeys(
    const std::vector<uint32_t>& list,
    const BatchSource& source,
    MeshOf meshes
) {
    PROFILE_SCOPE("InstanceBatch/Sort");
    const RenderObjects& objects = source.objects;
    const GLAssetMirror& mirror = source.mirror;
    const bool skinning = source.bones > 0;
    // Each object's key, and its hand-over's next level, go in slots of their own. The hand-overs are appended after, so the keys keep the objects' order on any number of workers.
    m_keying.resize(list.size());
    m_handOvers.resize(list.size());
    Platform::parallelFor(list.size(), [&](size_t i) {
        const uint32_t object = list[i];
        const bool mirrored = mirrors(objects.models[object]);
        const ObjectDraw& draw = objects.draws[object];
        const GLMaterial* gpu = mirror.getMaterial(draw.material);
        const bool sides = gpu && gpu->doubleSided();
        const auto keyOf = [&](uint32_t instance) {
            const MeshHandle& mesh = meshOf(objects, instance, meshes);
            const bool skinned     = skinning && drawsSkinned(draw, mirror.getMesh(mesh));
            const uint64_t kind    = draw.water != 0
                ? KIND_WATER
                : static_cast<uint64_t>(GLForwardPrograms::kindOf(gpu, skinned));
            return SortKey{ sortKey(draw.material, kind, sides, mesh, skinned, mirrored), instance };
        };
        const auto [level, next] = meshes == MeshOf::Eye
            ? eyeInstances(object, objects, mirror)
            : std::pair<uint32_t, uint32_t>{object, 0u};
        m_keying[i]    = keyOf(level);
        m_handOvers[i] = next != 0 ? std::optional<SortKey>(keyOf(next)) : std::nullopt;
    });
    for (const std::optional<SortKey>& next : m_handOvers) {
        if (next) m_keying.push_back(*next);
    }
    // The same keys in the same order keep the last build's sort.
    if (m_keying != m_listed) {
        m_listed.swap(m_keying);
        m_keys = m_listed;
        std::sort(
            m_keys.begin(),
            m_keys.end(),
            [](const SortKey& a, const SortKey& b) { return a.key < b.key; }
        );
    }
}

void GLInstanceBatcher::addRuns(const BatchSource& source, MeshOf meshes) {
    const RenderObjects& objects = source.objects;
    // Equal keys are one run; only its head's object is looked at.
    PROFILE_SCOPE("InstanceBatch/Runs");
    std::vector<uint32_t>& instances = m_list.instances();
    size_t i = 0;
    while (i < m_keys.size()) {
        const uint64_t key = m_keys[i].key;
        size_t end = i + 1;
        while (end < m_keys.size() && m_keys[end].key == key) ++end;

        const uint32_t head = m_keys[i].instance;
        // A run with no GL mesh writes no command, so its instances stay out of the list.
        if (const GLMesh* mesh = source.mirror.getMesh(meshOf(objects, head, meshes))) {
            const uint32_t first = static_cast<uint32_t>(instances.size());
            for (size_t j = i; j < end; ++j) instances.push_back(m_keys[j].instance);
            RunKind kind;
            kind.mesh     = mesh;
            kind.material = objects.draws[head & INSTANCE_OBJECT_MASK].material;
            kind.skinned  = ((key >> SKINNED_BIT) & 1u) != 0;
            kind.mirrored = ((key >> MIRRORED_BIT) & 1u) != 0;
            kind.water    = !kind.skinned && ((key >> KIND_SHIFT) & KIND_MASK) == KIND_WATER;
            addRun(kind, first, static_cast<uint32_t>(end - i));
        }
        i = end;
    }
}

const std::vector<InstanceDraw>& GLInstanceBatcher::buildBackToFront(
    const std::vector<uint32_t>& list,
    const BatchSource& source,
    const glm::vec3& eye,
    MeshOf meshes
) {
    if (!beginBuild(list)) return m_draws;
    sortByDistance(list, source.objects, eye);

    const RenderObjects& objects = source.objects;
    const GLAssetMirror& mirror = source.mirror;
    std::vector<uint32_t>& instances = m_list.instances();
    for (const auto& entry : m_farthestFirst) {
        const uint32_t object = entry.second;
        const ObjectDraw& draw = objects.draws[object];
        const bool mirrored = mirrors(objects.models[object]);
        const bool water    = draw.water != 0;
        const auto add = [&](uint32_t instance) {
            const GLMesh* mesh = mirror.getMesh(meshOf(objects, instance, meshes));
            if (!mesh) return;
            RunKind kind;
            kind.mesh     = mesh;
            kind.material = draw.material;
            kind.skinned  = source.bones > 0 && drawsSkinned(draw, mesh);
            kind.mirrored = mirrored;
            kind.water    = water && !kind.skinned;
            addRun(kind, static_cast<uint32_t>(instances.size()), 1);
            instances.push_back(instance);
        };
        if (meshes != MeshOf::Eye) {
            add(object);
            continue;
        }
        const auto [level, next] = eyeInstances(object, objects, mirror);
        add(level);
        if (next != 0) add(next);
    }

    m_list.upload(source.stream);
    return m_draws;
}

void GLInstanceBatcher::sortByDistance(
    const std::vector<uint32_t>& list,
    const RenderObjects& objects,
    const glm::vec3& eye
) {
    m_farthestFirst.clear();
    m_farthestFirst.reserve(list.size());
    for (const uint32_t object : list) {
        // Not to its origin, which the parts of one model often share.
        const glm::vec3 toEye = eye - objects.bounds[object].center();
        m_farthestFirst.emplace_back(glm::dot(toEye, toEye), object);
    }
    // The index settles a tie, as std::stable_sort would without allocating a buffer each call.
    std::sort(m_farthestFirst.begin(), m_farthestFirst.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
}

} // namespace Vkm::Engine

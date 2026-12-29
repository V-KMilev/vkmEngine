#include "offline/gl_fixed_world.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

#include "base/fnv1a.h"
#include "base/profiler.h"
#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "core/frame/render_objects.h"

namespace Vkm::Engine {

namespace {

template <typename AssetT>
uint64_t wordOf(const Handle<AssetT>& handle) {
    return static_cast<uint64_t>(handle.key.generation) << 32 | handle.key.index;
}

// By its key too, as a lightmap's place goes by that.
uint64_t cutsOf(const RenderObjects& objects, uint32_t o, bool casts) {
    const ObjectDraw& draw = objects.draws[o];
    static_assert(sizeof(glm::mat4) == 8 * sizeof(uint64_t), "A matrix is eight words");
    std::array<uint64_t, 12> words{};
    words[0] = objects.keys[o];
    words[1] = (casts ? 1u : 0u) | (draw.water != 0 ? 2u : 0u);
    words[2] = wordOf(objects.bases[o]);
    words[3] = wordOf(draw.material);
    std::memcpy(&words[4], &objects.models[o], sizeof(glm::mat4));
    return fnv1a64Words(words.data(), words.size());
}

// No shadow shows a color.
uint64_t looksOf(uint64_t cuts, const glm::vec3& color) {
    uint64_t words[2] = {};
    std::memcpy(words, &color, sizeof(color));
    return fnv1a64Words(words, 2, cuts);
}

Math::AABB boxOfObject(const RenderObjects& objects, uint32_t o, const std::optional<Math::AABB>& shape) {
    Math::AABB box = objects.bounds[o];
    if (shape) box.expand(Math::transform(objects.models[o], *shape));
    return box;
}

bool isSame(const Math::AABB& a, const Math::AABB& b) {
    return a.min == b.min && a.max == b.max;
}

} // namespace

void GLFixedWorld::follow(const RenderObjects& objects, const GLAssetMirror& mirror) {
    PROFILE_SCOPE("Bakes/FixedWorld");
    const auto unasked = [](const Part& part) { return !part.asked; };
    m_parts.erase(std::remove_if(m_parts.begin(), m_parts.end(), unasked), m_parts.end());
    for (Part& part : m_parts) part.asked = false;

    // Another cull's serials may be the last one's: its first frame sets allChanged.
    const bool changed = objects.allChanged || objects.fixedSerial != m_fixedSerial;
    const bool named   = objects.followsOn(m_serial);
    m_serial      = objects.serial;
    m_fixedSerial = objects.fixedSerial;
    if (changed) listChanged(objects, mirror, named);

    // A copy whose file is gone stops coming with no upload, so one that is coming is asked about each frame; a world gone over whole may name other assets by the handles it had.
    if ((named || !changed) && !m_coming && mirror.looksRevision() == m_looksRevision) return;
    m_looksRevision = mirror.looksRevision();
    look(objects, mirror);
}

void GLFixedWorld::listChanged(const RenderObjects& objects, const GLAssetMirror& mirror, bool named) {
    // No list names what is gone from the end.
    const size_t count = objects.draws.size();
    for (size_t o = count; o < m_objects.size(); ++o) remove(static_cast<uint32_t>(o));
    m_objects.resize(count);

    const auto relist = [&](uint32_t o, bool fixed, bool casts) {
        const Object& was = m_objects[o];
        // Named for its level of detail alone, or as it was.
        const bool same = fixed && was.drawn != NONE
            && was.looks == looksOf(cutsOf(objects, o, casts), objects.draws[o].color)
            && isSame(was.box, boxOfObject(objects, o, m_drawn[was.drawn].shape));
        if (same) return;
        remove(o);
        if (fixed) add(objects, o, casts, mirror);
    };
    const uint32_t* scene = objects.scene.data();
    if (named) {
        const auto isListed = [scene](size_t from, size_t to, uint32_t o) {
            return std::binary_search(scene + from, scene + to, o);
        };
        for (const uint32_t o : objects.remade) {
            const bool casts = isListed(0, objects.fixedCasterCount, o);
            const bool fixed = casts
                || (objects.draws[o].fixed && isListed(objects.casterCount, objects.scene.size(), o));
            relist(o, fixed, casts);
        }
        return;
    }

    // The run of `scene` each object is in, marked in one pass.
    ++m_passes;
    enum Run : uint8_t { NO_FIXED, FIXED, CASTS };
    std::vector<uint8_t> runOf(count, NO_FIXED);
    for (size_t i = 0; i < objects.fixedCasterCount; ++i) runOf[scene[i]] = CASTS;
    for (size_t i = objects.casterCount; i < objects.scene.size(); ++i) {
        if (objects.draws[scene[i]].fixed) runOf[scene[i]] = FIXED;
    }
    for (uint32_t o = 0; o < count; ++o) relist(o, runOf[o] != NO_FIXED, runOf[o] == CASTS);
}

void GLFixedWorld::add(const RenderObjects& objects, uint32_t o, bool casts, const GLAssetMirror& mirror) {
    const uint32_t place = drawnWith(objects.bases[o], objects.draws[o].material, mirror);
    Drawn& drawn = m_drawn[place];
    Object& object = m_objects[o];
    object.cuts  = cutsOf(objects, o, casts);
    object.looks = looksOf(object.cuts, objects.draws[o].color);
    object.box   = boxOfObject(objects, o, drawn.shape);
    object.drawn = place;
    object.at    = static_cast<uint32_t>(drawn.objects.size());
    object.casts = casts;
    drawn.objects.push_back(o);

    m_looks += object.looks;
    m_cuts  += object.cuts;
    for (Part& part : m_parts) {
        if (isIn(part, object)) addTo(part, object);
    }
}

void GLFixedWorld::remove(uint32_t o) {
    Object& object = m_objects[o];
    if (object.drawn == NONE) return;
    m_looks -= object.looks;
    m_cuts  -= object.cuts;
    for (Part& part : m_parts) {
        if (isIn(part, object)) removeFrom(part, object);
    }

    Drawn& drawn = m_drawn[object.drawn];
    const uint32_t last = drawn.objects.back();
    drawn.objects[object.at] = last;
    m_objects[last].at       = object.at;
    drawn.objects.pop_back();
    if (drawn.objects.empty()) {
        m_drawnOf.erase({wordOf(drawn.mesh), wordOf(drawn.material)});
        m_freeDrawn.push_back(object.drawn);
        drawn = {};
    }
    object = {};
}

uint32_t GLFixedWorld::drawnWith(
    const MeshHandle& mesh,
    const MaterialHandle& material,
    const GLAssetMirror& mirror
) {
    const bool again = m_lastDrawn != NONE && m_drawn[m_lastDrawn].mesh == mesh
        && m_drawn[m_lastDrawn].material == material;
    if (again) return m_lastDrawn;

    const auto next = static_cast<uint32_t>(m_freeDrawn.empty() ? m_drawn.size() : m_freeDrawn.back());
    const auto [at, made] = m_drawnOf.try_emplace({wordOf(mesh), wordOf(material)}, next);
    m_lastDrawn = at->second;
    if (!made) return m_lastDrawn;

    if (m_freeDrawn.empty()) m_drawn.emplace_back();
    else                     m_freeDrawn.pop_back();
    Drawn& drawn = m_drawn[next];
    drawn.mesh     = mesh;
    drawn.material = material;
    lookAt(drawn, mirror);
    m_coming = m_coming || drawn.coming;
    return next;
}

void GLFixedWorld::look(const RenderObjects& objects, const GLAssetMirror& mirror) {
    m_coming = false;
    for (Drawn& drawn : m_drawn) {
        if (drawn.objects.empty()) continue;
        const std::optional<Math::AABB> was = drawn.shape;
        lookAt(drawn, mirror);
        m_coming = m_coming || drawn.coming;
        if (was.has_value() == drawn.shape.has_value() && (!was || isSame(*was, *drawn.shape))) continue;

        for (const uint32_t o : drawn.objects) {
            Object& object = m_objects[o];
            const Math::AABB box = boxOfObject(objects, o, drawn.shape);
            if (isSame(box, object.box)) continue;
            for (Part& part : m_parts) {
                if (isIn(part, object)) removeFrom(part, object);
            }
            object.box = box;
            for (Part& part : m_parts) {
                if (isIn(part, object)) addTo(part, object);
            }
        }
    }
}

void GLFixedWorld::lookAt(Drawn& drawn, const GLAssetMirror& mirror) {
    const GLMesh* mesh = mirror.getMesh(drawn.mesh);
    const GLMaterial* material = mirror.getMaterial(drawn.material);
    // By the handles too, or two materials that traded their cuts would leave the sum as it was.
    const uint64_t ids[3] = {wordOf(drawn.mesh), wordOf(drawn.material), mesh ? mesh->uploadId() : 0};
    const uint64_t named  = fnv1a64Words(ids, 3);
    const uint64_t look   = material ? material->look() : 0;
    const bool     opaque = material && material->type() == MaterialType::Opaque;
    const uint64_t cut[2] = {material ? material->cut() : 0, opaque ? 1u : 0u};
    drawn.shape  = mesh ? std::optional(mesh->bounds()) : std::nullopt;
    drawn.looks  = fnv1a64Words(&look, 1, named);
    drawn.cuts   = fnv1a64Words(cut, 2, named);
    drawn.coming = mirror.isComing(drawn.mesh) || mirror.isComing(drawn.material);
}

uint64_t GLFixedWorld::digest(Reads reads) const {
    uint64_t sum = reads == Reads::Looks ? m_looks : m_cuts;
    for (const Drawn& drawn : m_drawn) sum += reads == Reads::Looks ? drawn.looks : drawn.cuts;
    return sum;
}

uint64_t GLFixedWorld::digest(const Math::AABB& region, Reads reads) const {
    return digestOf(partOf(region), reads);
}

bool GLFixedWorld::isUp(const Math::AABB& region) const {
    return isPartUp(partOf(region));
}

uint64_t GLFixedWorld::shadeDigest(const Math::AABB& region, const glm::vec3& sun) const {
    return sun == glm::vec3(0.0f) ? 0 : digestOf(partOf(region, sun), Reads::Cuts);
}

bool GLFixedWorld::isShadeUp(const Math::AABB& region, const glm::vec3& sun) const {
    return sun == glm::vec3(0.0f) || isPartUp(partOf(region, sun));
}

bool GLFixedWorld::isPartUp(const Part& part) const {
    const auto coming = [&](const Use& use) { return m_drawn[use.drawn].coming; };
    return std::none_of(part.uses.begin(), part.uses.end(), coming);
}

uint64_t GLFixedWorld::digestOf(const Part& part, Reads reads) const {
    uint64_t sum = reads == Reads::Looks ? part.looks : part.cuts;
    for (const Use& use : part.uses) {
        const Drawn& drawn = m_drawn[use.drawn];
        sum += reads == Reads::Looks ? drawn.looks : drawn.cuts;
    }
    return sum;
}

bool GLFixedWorld::isIn(const Part& part, const Object& object) {
    const ShadedRegion& shaded = part.shaded;
    if (part.sun != glm::vec3(0.0f)) return object.casts && shaded.isShadedBy(shaded.seen(object.box));
    return glm::all(glm::lessThanEqual(object.box.min, part.region.max))
        && glm::all(glm::greaterThanEqual(object.box.max, part.region.min));
}

void GLFixedWorld::addTo(Part& part, const Object& object) {
    part.looks += object.looks;
    part.cuts  += object.cuts;
    const auto before = [](const Use& use, uint32_t drawn) { return use.drawn < drawn; };
    const auto at = std::lower_bound(part.uses.begin(), part.uses.end(), object.drawn, before);
    if (at != part.uses.end() && at->drawn == object.drawn) ++at->count;
    else part.uses.insert(at, {object.drawn, 1});
}

void GLFixedWorld::removeFrom(Part& part, const Object& object) {
    part.looks -= object.looks;
    part.cuts  -= object.cuts;
    const auto before = [](const Use& use, uint32_t drawn) { return use.drawn < drawn; };
    const auto at = std::lower_bound(part.uses.begin(), part.uses.end(), object.drawn, before);
    if (--at->count == 0) part.uses.erase(at);
}

const GLFixedWorld::Part& GLFixedWorld::partOf(const Math::AABB& region, const glm::vec3& sun) const {
    for (Part& part : m_parts) {
        if (part.sun != sun || !isSame(part.region, region)) continue;
        part.asked = true;
        return part;
    }
    ++m_passes;
    Part part;
    part.region = region;
    part.sun    = sun;
    part.asked  = true;
    if (sun != glm::vec3(0.0f)) part.shaded = ShadedRegion::of(region, sun);
    for (const Object& object : m_objects) {
        if (object.drawn != NONE && isIn(part, object)) addTo(part, object);
    }
    m_parts.push_back(std::move(part));
    return m_parts.back();
}

} // namespace Vkm::Engine

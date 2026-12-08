#include "storage/gl_decal_bins.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <optional>
#include <utility>

#include "vkm_log/assert.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader_base.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_layer_maps.h"
#include "asset/gl_material.h"
#include "asset/gl_upload_sizes.h"
#include "base/math/frustum.h"
#include "convention/gl_bindings.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

static_assert(sizeof(DecalData) % 16 == 0, "DecalData must match the std430 Decal");

// Records whose bytes every storage block offset alignment divides: the drawn ones are bound from a multiple of it.
constexpr uint32_t RECORDS_A_STEP =
    MOST_OFFSET_ALIGNMENT / std::gcd(uint32_t{sizeof(DecalData)}, MOST_OFFSET_ALIGNMENT);

// The decals' bounds cut to the world box around the view's frustum, which holds every fragment it draws.
Math::AABB inSight(const RenderView& view) {
    Math::AABB sight = Math::AABB::empty();
    for (uint32_t corner = 0; corner < 8; ++corner) {
        const auto      side  = [corner](uint32_t bit) { return (corner & bit) != 0 ? 1.0f : -1.0f; };
        const glm::vec4 world = view.camera.invViewProj * glm::vec4(side(1u), side(2u), side(4u), 1.0f);
        sight.expand(glm::vec3(world) / world.w);
    }
    const Math::AABB& bounds = view.lists.decals.bounds;
    Math::AABB cut{glm::max(bounds.min, sight.min), glm::min(bounds.max, sight.max)};
    // The frustum's test passes some boxes off its corners, whose cut holds nothing: a point then.
    cut.max = glm::max(cut.min, cut.max);
    return cut;
}

} // namespace

GLDecalBins::GLDecalBins()  = default;
GLDecalBins::~GLDecalBins() = default;

bool GLDecalBins::shown(const RenderView& view) {
    const DecalSet& set = view.lists.decals;
    if (set.empty()) return false;
    return Math::frustumIntersectsAABB(Math::extractFrustum(view.camera.viewProjection), set.bounds);
}

bool GLDecalBins::update(const RenderView& view, const GLAssetMirror& mirror, Vkm::OpenGL::StreamRing& stream) {
    const DecalSet& set = view.lists.decals;
    m_count = 0;
    if (!copyRecords(set, stream)) return false;

    m_materialScratch.clear();
    for (const MaterialHandle& handle : *set.materials) m_materialScratch.push_back(materialOf(handle, mirror));
    const auto materialBytes = static_cast<uint32_t>(m_materialScratch.size() * sizeof(Material));
    if (!m_materials.upload(stream, m_materialScratch.data(), materialBytes)) return false;
    const auto records = static_cast<uint32_t>(set.records->size());
    m_first = std::min(records, (set.first + RECORDS_A_STEP - 1) / RECORDS_A_STEP * RECORDS_A_STEP);
    m_count = records - m_first;
    return true;
}

bool GLDecalBins::copyRecords(const DecalSet& set, Vkm::OpenGL::StreamRing& stream) {
    const bool ours = set.source == m_source;
    if (ours && set.version == m_version) return true;
    const std::vector<DecalData>& records = *set.records;
    const auto bytes = static_cast<uint32_t>(records.size() * sizeof(DecalData));
    if (ours && set.version == m_version + 1) {
        // One change behind: that change's range, over the copy the last one left.
        m_records.resize(stream, bytes);
        const auto offset = static_cast<uint32_t>(set.changedFirst * sizeof(DecalData));
        const auto length = static_cast<uint32_t>((set.changedEnd - set.changedFirst) * sizeof(DecalData));
        m_records.patch(stream, offset, records.data() + set.changedFirst, length);
    } else if (!m_records.upload(stream, records.data(), bytes) && bytes > 0) {
        return false;
    }
    m_source  = set.source;
    m_version = set.version;
    return true;
}

GLDecalBins::Grid GLDecalBins::gridFor(const Math::AABB& bounds, float size, uint32_t capacity) {
    VKM_ASSERT(size > 0.0f, "a decal with no extent holds no surface, so none is binned");
    const glm::dvec3 extent = glm::dvec3(bounds.max - bounds.min);
    const double most = mostCells(capacity);
    // An axis holds its extent over the edge, rounded down, plus one cells: never more than this, which falls as the edge widens.
    const auto atMost = [&](double edge) {
        const glm::dvec3 cells = extent / edge + 1.0;
        return cells.x * cells.y * cells.z;
    };

    double edge = size;
    if (atMost(edge) > most) {
        // Halved down to the narrowest edge that fits; at the widest, no axis holds more than the cube root of most.
        double narrow = edge;
        double wide   = std::max({extent.x, extent.y, extent.z}) / (std::cbrt(most) - 1.0);
        for (double middle = 0.5 * (narrow + wide); narrow < middle && middle < wide; middle = 0.5 * (narrow + wide)) {
            (atMost(middle) > most ? narrow : wide) = middle;
        }
        edge = wide;
    }
    return Grid{bounds.min, static_cast<float>(edge), glm::uvec3(glm::floor(extent / edge) + 1.0)};
}

void GLDecalBins::clearCells(const RenderView& view, Vkm::OpenGL::StreamRing& stream) {
    // The cells keep the most a frame has asked for, so a count that wavers makes them once.
    uint32_t capacity = std::max(m_capacity, WORD_BITS);
    while (capacity < m_count) capacity *= 2;
    if (capacity != m_capacity) {
        if (m_cells.id() != 0) stream.retire(std::move(m_cells));
        const uint64_t bytes = uint64_t{mostCells(capacity)} * cellBytes(capacity);
        m_cells    = Vkm::OpenGL::Buffer("decal_bins.cells", static_cast<uint32_t>(bytes), nullptr, 0);
        m_capacity = capacity;
    }
    m_grid = gridFor(inSight(view), view.lists.decals.size, m_capacity);
    m_cells.clear(GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
}

void GLDecalBins::release(Vkm::OpenGL::StreamRing& stream) {
    if (m_cells.id() != 0) stream.retire(std::move(m_cells));
    m_capacity = 0;
}

void GLDecalBins::bindGrid(Vkm::OpenGL::ShaderBase& program) const {
    program.setUniform1i("u_decalWords", static_cast<int32_t>(wordsFor(m_capacity)));
    program.setUniform4f("u_decalGrid", m_grid.low.x, m_grid.low.y, m_grid.low.z, m_grid.edge);
    program.setUniform3iv("u_decalCells", glm::ivec3(m_grid.cells));
}

void GLDecalBins::bind() const {
    namespace Points = GLBindings::SSBOBindingPoints;
    const Vkm::OpenGL::BufferSpan records = m_records.span();
    const auto skipped = static_cast<uint32_t>(m_first * sizeof(DecalData));
    const Vkm::OpenGL::BufferSpan drawn{records.buffer, skipped, records.bytes - skipped};
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, Points::DECALS, drawn);
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, Points::DECAL_MATERIALS, m_materials.span());
    if (m_cells.id() != 0) Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, Points::DECAL_CELLS, m_cells.span());
}

GLDecalBins::Material GLDecalBins::materialOf(const MaterialHandle& handle, const GLAssetMirror& mirror) {
    const GLMaterial* material = mirror.getMaterial(handle);
    Material out;
    if (!material) {
        out.maps.y = MAP_COMING;
        return out;
    }
    const MaterialUBO& values = material->values();
    out.albedo  = values.albedo;
    out.surface = glm::vec4(values.roughness, values.metallic, values.ao, values.normalScale);

    // Past the arrays' layers it draws in its color alone.
    const std::optional<uint32_t> layer = mirror.decalLayerOf(handle);
    if (!layer) return out;
    const GLLayerMaps::Held held = mirror.decalMaps().mapsAt(*layer);
    out.maps.x = *layer;
    // It waits for every map its material has, so that none shows after the others.
    const auto mark = [&](uint32_t bit, bool isHeld, bool isMeant) {
        if (isHeld) out.maps.y |= bit;
        else if (isMeant) out.maps.y |= MAP_COMING;
    };
    namespace Slots = GLBindings::TextureSlots;
    const auto has = [&](uint32_t slot) { return static_cast<bool>(material->mapAt(slot)); };
    mark(MAP_COLOR, held.albedo, has(Slots::ALBEDO));
    mark(MAP_NORMAL, held.normal, has(Slots::NORMAL));
    mark(MAP_SURFACE, held.surface, has(Slots::AO_METALLIC_ROUGHNESS) || has(Slots::METALLIC_ROUGHNESS));
    return out;
}

} // namespace Vkm::Engine

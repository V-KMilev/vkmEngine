#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "frame/water/gl_water.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_log/logger.h"
#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/core/context.h"

#include "gl_profiler.h"
#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "asset/gl_spent_textures.h"
#include "convention/gl_depth.h"
#include "convention/gl_mip_levels.h"
#include "frame/gl_object_buffer.h"
#include "frame/gl_skin_palette.h"
#include "core/frame/render_objects.h"
#include "core/frame/water/wave_frame.h"
#include "ecs/settings/environment.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

namespace Groups = GLBindings::ComputeGroups;

constexpr float TILE_RATIO = 7.93f;  ///< A ripple field repeats every this many of its longest ripples: not whole, so no field's repeat lines up with another's.

constexpr float MAX_ANISOTROPY = 8.0f;  ///< Anisotropic taps along a grazing view of the sea.

// The shore's square: meters on an edge, texels across it, and how far ahead of the eye its middle lies, in edges.
constexpr float SHORE_EDGE  = 128.0f;
constexpr int   SHORE_SIZE  = 512;
constexpr float SHORE_AHEAD = 0.3f;

constexpr int SHORE_WATER = 128;  ///< Texels across the water's height over the square, one a meter.

constexpr float SHORE_REACH = 2.0f;  ///< How far round a point the distance transform looks, in waterline widths; waterlineFoam (water.glsl) keeps inside it.

constexpr float SHORE_DEPTH = 2.0f;  ///< Meters under the water's lowest the shore still draws: deeper counts past any reach.
constexpr float SHORE_ROOM  = 1.0f;  ///< Meters over the highest top from which the shore is looked down on, so none is cut off.

constexpr float SHORE_TEXEL = SHORE_EDGE / static_cast<float>(SHORE_SIZE);  ///< Meters a texel of the shore's square spans.
constexpr int   SHORE_MOST  = static_cast<int>(SHORE_REACH * Water::MOST_WATERLINE / SHORE_TEXEL);  ///< The reach of the widest waterline, in texels: whole, as the texel divides it.
static_assert(
    static_cast<float>(SHORE_MOST) * SHORE_TEXEL == SHORE_REACH * Water::MOST_WATERLINE,
    "the shore's texels span the widest reach whole"
);

// Only when no material is bound.
bool joins(const InstanceDraw& draw, const InstanceDraw& next) {
    return next.skinned == draw.skinned && next.mirrored == draw.mirrored
        && next.mesh->page() == draw.mesh->page() && next.first == draw.first + draw.count;
}

std::unique_ptr<Vkm::OpenGL::Texture> shoreTexture(
    const char* name,
    GLenum format,
    uint32_t size = SHORE_SIZE
) {
    return std::make_unique<Vkm::OpenGL::Texture>(
        name,
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, format, size, size}
    );
}

} // namespace

GLWater::GLWater()
    : m_swellRows("scene/water/swell")
    , m_swellColumns("scene/water/swell/columns")
    , m_ripples("scene/water/ripples")
    , m_ripplesColumns("scene/water/ripples/columns")
    , m_ripplesDown("scene/water/ripples/down")
    , m_shoreDraw("scene/water/shore")
    , m_shoreDrawSkinned("scene/water/shore", {"SKINNED"})
    , m_shoreWater("scene/water/shore/water")
    , m_shoreRows("scene/water/shore/rows")
    , m_shoreColumns("scene/water/shore/columns") {}

GLWater::~GLWater() = default;

bool GLWater::onGrid(const RenderObjects& objects, uint32_t object) {
    const uint16_t water = objects.draws[object].water;
    return water != 0 && objects.waters[water - 1u].moves.waves > 0.0f;
}

void GLWater::prepare(
    const RenderView& view,
    const std::vector<uint32_t>& listed,
    const WaterDrawing& drawing
) {
    const RenderObjects& objects = *view.objects;
    const WaveFrame& waves = view.lists.waves;
    m_objects = &objects;
    m_grids.clear();

    // A grid's vertices lie half the swell's shortest wave apart.
    const WaveShape& shape = view.environment->waves.shape;
    if (m_spaced != shape) {
        m_spacing = 0.5f * Swell::shortestOf(shape);
        m_spaced  = shape;
    }

    // Any water, any with waves, and the nearest with a waterline. It rests at its box's top less its share of the waves' rise, by which the cull grew the box.
    m_shown = false;
    bool swelling = false;
    Shore shore;
    const float rise = waves.surface.maxDisplacement().y;
    float nearest    = INFINITY;
    if (!objects.waters.empty()) {
        for (const uint32_t object : listed) {
            const uint16_t water = objects.draws[object].water;
            if (water == 0) continue;
            m_shown = true;
            const Water& body     = objects.waters[water - 1u].moves;
            const Math::AABB& box = objects.bounds[object];
            const float apart     = box.distanceTo(view.camera.position);
            if (body.waterline > 0.0f && apart < nearest) {
                const float share = std::max(body.waves, 0.0f);
                nearest = apart;
                shore   = {box.max.y - share * rise, body.waterline, share};
            }
            if (body.waves <= 0.0f) continue;
            swelling = true;
            if (const GLMesh* mesh = drawing.mirror.getMesh(objects.draws[object].mesh)) {
                layGrid(objects, object, mesh->bounds(), m_spacing);
            }
        }
    }
    m_widened.endPass();
    drawMaps(view, swelling, shore, drawing);
}

void GLWater::drawMaps(
    const RenderView& view,
    bool swelling,
    const Shore& shore,
    const WaterDrawing& drawing
) {
    const WaveFrame& waves = view.lists.waves;
    const bool rippling    = waves.ripples.any() && m_shown;
    upload(waves, rippling);
    if (m_shown) uploadBodies(view.objects->waters, drawing.stream);
    // The ripples' textures are made when the scene has water, not when it is first seen, and held only while it has.
    if (view.objects->waters.empty()) release(drawing.stream, drawing.spent);
    else                              makeFields();

    m_swelled = false;
    if (swelling) {
        PROFILE_GPU_SCOPE("Water/Swell");
        drawSwell(waves);
    }
    if (rippling) {
        PROFILE_GPU_SCOPE("Water/Ripples");
        drawRipples(view.frameSeconds);
    } else {
        // What the fields show would be stale when water draws them again.
        m_rippled = false;
    }
    if (!m_shown || shore.waterline <= 0.0f) {
        m_shoreArea = glm::vec4(0.0f);
        return;
    }
    // This frame's level, though the shore read at it may be one captured a little before.
    m_shoreLevel = shore.level;
    PROFILE_GPU_SCOPE("Water/Shore");
    captureShore(view, shore, drawing);
}

void GLWater::forget() {
    m_rippled   = false;
    m_shoreArea = glm::vec4(0.0f);
}

void GLWater::release(Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent) {
    forget();
    for (auto* buffer : {&m_swellSpectrum, &m_swell}) {
        if (*buffer) stream.retire(std::move(**buffer));
        buffer->reset();
    }
    m_swellVersion = 0;
    for (auto* texture : {&m_rows, &m_fields, &m_height, &m_under, &m_underDepth, &m_over, &m_overDepth, &m_half, &m_shore}) spent.retire(*texture);
}

void GLWater::layGrid(const RenderObjects& objects, uint32_t object, const Math::AABB& box, float spacing) {
    const glm::mat4& model  = objects.models[object];
    const glm::vec2  extent = glm::vec2(box.max.x - box.min.x, box.max.z - box.min.z);
    // Cells along a side: its meters in the world over the spacing.
    const auto wanted = [spacing](float meters) { return std::ceil(meters / std::max(spacing, 1e-3f)); };
    const auto cells = [&](float meters) {
        return static_cast<uint32_t>(std::clamp(wanted(meters), 1.0f, static_cast<float>(MOST_GRID_CELLS)));
    };
    const float across = glm::length(glm::vec3(model[0])) * extent.x;
    const float along  = glm::length(glm::vec3(model[2])) * extent.y;
    const float most   = static_cast<float>(MOST_GRID_CELLS);
    if ((wanted(across) > most || wanted(along) > most) && m_widened.report()) {
        LOG_WARNING(
            "A water %.0f x %.0f m wide asks cells of %.2f m, past the %u a side its grid takes: "
            "its cells widen, and waves under two of them are drawn coarser",
            static_cast<double>(across),
            static_cast<double>(along),
            static_cast<double>(spacing),
            MOST_GRID_CELLS
        );
    }
    WaterGrid grid;
    grid.object   = object;
    grid.material = objects.draws[object].material;
    grid.area     = glm::vec4(box.min.x, box.min.z, extent);
    grid.cells    = {cells(across), cells(along)};
    grid.level    = box.max.y;
    grid.mirrored = glm::determinant(glm::mat3(model)) < 0.0f;
    m_grids.push_back(grid);
}

void GLWater::bind(Vkm::OpenGL::Shader& program) const {
    namespace SSBO = GLBindings::SSBOBindingPoints;
    m_block.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::WAVES);
    if (m_bodies) Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::WATER_BODIES, m_bodies);
    // With no swell this frame or no ripples, their units are left alone.
    if (m_swelled) Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::SWELL, m_swell->span());
    if (m_rippled) m_fields->bindSlot(GLBindings::WaterTextureSlots::RIPPLES);
    if (!program.hasUniform("u_shore")) return;
    if (m_shoreArea.w > 0.0f) m_shore->bindSlot(GLBindings::WaterTextureSlots::SHORE);
    program.setUniform4fv("u_shore", m_shoreArea);
    program.setUniform1f("u_shoreLevel", m_shoreLevel);
}

void GLWater::drawGrid(const WaterGrid& grid, Vkm::OpenGL::Shader& program) const {
    program.setUniform1i("u_gridObject", static_cast<int32_t>(grid.object) + 1);
    program.setUniform4fv("u_gridArea", grid.area);
    program.setUniform3fv("u_gridCells", glm::vec3(grid.cells, grid.level));
    // A strip a row of cells, two vertices a column.
    const GLenum front = turnForMirror(grid.mirrored);
    m_restVertices.array().drawArraysInstanced(
        GL_TRIANGLE_STRIP,
        0,
        static_cast<int32_t>(2 * (grid.cells.x + 1)),
        static_cast<int32_t>(grid.cells.y)
    );
    Vkm::OpenGL::setFrontFace(front);
    // A run drawn next with this program draws its mesh.
    program.setUniform1i("u_gridObject", 0);
}

void GLWater::upload(const WaveFrame& waves, bool rippling) {
    WaveUBO data{};
    float squeeze = 0.0f;
    const WaveSurface& surface = waves.surface;
    data.place  = glm::vec4(surface.center, surface.calmRadius, surface.stillRadius);
    data.detail = glm::vec4(waves.detailDrift, 1.0f / WaveSettings::DETAIL_SCALE, 0.0f);
    // The swell's cascades and moment; its squeeze a crest rarely passes, Swell::RARE_SPREADS of its spread.
    if (const SwellMoment* swell = surface.swell.get()) {
        const Swell& spectrum = swell->swell();
        // Each cascade's size in data.swell's xyz, which hold MAX_SWELL_CASCADES.
        const uint32_t most     = MAX_SWELL_CASCADES;
        const uint32_t cascades = std::min(spectrum.cascadeCount(), most);
        data.detail.w = static_cast<float>(cascades);
        for (uint32_t c = 0; c < cascades; ++c) data.swell[c] = spectrum.cascade(c).size;
        data.swell.w = swell->cycle();
        squeeze      = Swell::RARE_SPREADS * spectrum.squeezeSpread();
    }
    for (uint32_t i = 0; i < WaveSettings::MAX_SURGES; ++i) {
        const WaveSurge& surge = surface.surges[i];
        data.surges[2 * i]     = glm::vec4(surge.center, surge.direction);
        data.surges[2 * i + 1] = glm::vec4(surge.height, surge.halfWidth, surge.halfLength, 0.0f);
    }

    // Each field is TILE_RATIO of its longest ripple across. The ripples' squeeze is choppiness times |k| h; its spread is choppiness times the slope's deviation.
    const Ripples& on = waves.ripples;
    float ripples     = 0.0f;
    if (rippling) {
        // A field's band ends below its grid's last whole bin, half a field across, so its ripples stay their own conjugates' mirror: past that the band is cut short.
        const float lastBin  = static_cast<float>(RIPPLE_FIELD_SIZE / 2 - 1);
        const float widest   = std::pow(lastBin / TILE_RATIO, static_cast<float>(RIPPLE_FIELDS));
        const float shortest = std::min(on.shortest, on.longest * widest);
        for (int f = 0; f < RIPPLE_FIELDS; ++f) {
            const float share = static_cast<float>(f) / RIPPLE_FIELDS;
            data.bands[f] = on.longest * std::pow(shortest / on.longest, share);
            data.tiles[f] = data.bands[f] / (glm::two_pi<float>() * TILE_RATIO);
        }
        const WaveSpectrum& spectrum = on.spectrum;
        const float turn = static_cast<float>(glm::two_pi<double>() / WaveSpectrum::LOOP);

        data.bands.w  = shortest;
        data.spectrum = glm::vec4(spectrum.peak, spectrum.alpha, spectrum.depth, spectrum.heightScale);
        data.spread   = glm::vec4(spectrum.wind, spectrum.spreadPower, spectrum.spreadScale);
        data.rippling = glm::vec4(on.cycle, turn, on.choppiness, static_cast<float>(on.seed));
        // Summed again only when the spectrum or the band changes.
        if (data.spectrum != m_rippleSpectrum || data.bands != m_rippleBands) {
            m_rippleSpectrum = data.spectrum;
            m_rippleBands    = data.bands;
            m_rippleSlope    = std::sqrt(spectrum.slopeVariance(on.longest, shortest));
        }
        ripples = Swell::RARE_SPREADS * on.choppiness * m_rippleSlope;
    }
    const float fields = rippling ? static_cast<float>(RIPPLE_FIELDS) : 0.0f;
    data.squeeze = glm::vec4(squeeze, fields, surface.significantHeight(), ripples);

    m_block.send(data);
    m_block.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::WAVES);
}

void GLWater::uploadBodies(const std::vector<IcedWater>& waters, Vkm::OpenGL::StreamRing& stream) {
    // Never empty, so the table always exists to be bound.
    m_packed.assign(std::max<size_t>(waters.size(), 1), WaterBodyGPU{});
    for (size_t i = 0; i < waters.size(); ++i) {
        const Water& water = waters[i].moves;
        m_packed[i].shares = glm::vec4(water.waves, water.ripples, water.flow, water.foam);
        m_packed[i].shore  = glm::vec4(water.waterline, waters[i].frozen, 0.0f, 0.0f);
    }
    const auto bytes = static_cast<uint32_t>(m_packed.size() * sizeof(WaterBodyGPU));
    m_bodies = stream.write(m_packed.data(), bytes);
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::WATER_BODIES, m_bodies);
}

void GLWater::drawSwell(const WaveFrame& waves) {
    const SwellMoment* moment = waves.surface.swell.get();
    if (!moment) return;
    const Swell& swell = moment->swell();
    constexpr uint32_t TEXELS = uint32_t(SWELL_FIELD) * SWELL_FIELD;
    const uint32_t cascades = swell.cascadeCount();

    // A new swell: its spectrum up, and its grids' foam from none.
    if (swell.version() != m_swellVersion) {
        std::vector<glm::vec4> spectrum(size_t(TEXELS) * cascades);
        for (uint32_t c = 0; c < cascades; ++c) {
            const SwellBin* bins = swell.bins(c);
            for (uint32_t i = 0; i < TEXELS; ++i) {
                spectrum[size_t(c) * TEXELS + i] = glm::vec4(bins[i].height, bins[i].turns, 0.0f);
            }
        }
        const auto bytes = uint32_t(spectrum.size() * sizeof(glm::vec4));
        m_swellSpectrum = std::make_unique<Vkm::OpenGL::Buffer>(
            "water_swell_spectrum",
            bytes,
            spectrum.data()
        );
        if (!m_swell) {
            // Every cascade's texels, two vec4s each, then their foam (shaders/opengl/include/waves.glsl).
            const auto texel = uint32_t(2 * sizeof(glm::vec4) + sizeof(float));
            const auto grids = uint32_t(MAX_SWELL_CASCADES) * TEXELS * texel;
            m_swell = std::make_unique<Vkm::OpenGL::Buffer>("water_swell", grids);
        }
        m_swell->clear(GL_R32F, GL_RED, GL_FLOAT, nullptr);
        m_swellVersion = swell.version();
        m_foamTime     = waves.surface.time;
    }
    // The waves' seconds since the last draw, not the frame's: paused, the foam stays as they do.
    const auto shed = static_cast<float>(std::max(waves.surface.time - m_foamTime, 0.0));
    m_foamTime = waves.surface.time;

    namespace SSBO = GLBindings::SSBOBindingPoints;
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::SWELL_SPECTRUM, m_swellSpectrum->span());
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, SSBO::SWELL, m_swell->span());
    m_swellRows.setUniform1f("u_choppiness", swell.choppiness());
    m_swellRows.dispatch(1, uint32_t(SWELL_FIELD), cascades);
    Vkm::OpenGL::memoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    m_swellColumns.setUniform1f("u_seconds", shed);
    m_swellColumns.dispatch(uint32_t(SWELL_FIELD), 1, cascades);
    Vkm::OpenGL::memoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    m_swelled = true;
}

void GLWater::makeFields() {
    if (m_fields) return;
    const uint32_t side = RIPPLE_FIELD_SIZE;
    const Vkm::OpenGL::TextureShape rows = {GL_TEXTURE_2D_ARRAY, GL_RGBA32F, side, side, RIPPLE_FIELDS, 1};
    m_rows = std::make_unique<Vkm::OpenGL::Texture>("water_ripple_rows", rows);

    const uint32_t levels = mipLevelsDownTo(side, side, 2);
    const Vkm::OpenGL::TextureShape fields = {
        GL_TEXTURE_2D_ARRAY,
        GL_RGBA16F,
        side,
        side,
        RIPPLE_FIELDS,
        levels
    };
    Vkm::OpenGL::Sampling tiled;
    tiled.wrapS         = GL_REPEAT;
    tiled.wrapT         = GL_REPEAT;
    tiled.minFilter     = GL_LINEAR_MIPMAP_LINEAR;
    tiled.maxAnisotropy = MAX_ANISOTROPY;
    m_fields            = std::make_unique<Vkm::OpenGL::Texture>("water_ripples", fields, tiled);

}

void GLWater::drawRipples(float seconds) {
    if (!m_rippled || seconds <= 0.0f) {
        for (uint32_t field = 0; field < RIPPLE_FIELDS; ++field) {
            drawField(field);
            m_fieldsDue[field] = -static_cast<float>(field) / static_cast<float>(RIPPLE_FIELDS);
        }
        m_rippled = true;
        return;
    }
    // Due from half a draw, so a frame rate near FIELD_RATE draws every frame; a hitch is not made up.
    for (uint32_t field = 0; field < RIPPLE_FIELDS; ++field) {
        m_fieldsDue[field] = std::min(m_fieldsDue[field] + seconds * FIELD_RATE, 1.5f);
        if (m_fieldsDue[field] < 0.5f) continue;
        m_fieldsDue[field] -= 1.0f;
        drawField(field);
    }
}

void GLWater::drawField(uint32_t field) {
    // A row a group, then a column: both transforms of a line run in shared memory.
    const uint32_t lines = static_cast<uint32_t>(RIPPLE_FIELD_SIZE);
    m_ripples.setUniform1i("u_field", static_cast<int>(field));
    m_rows->bindImage(0, GL_WRITE_ONLY);
    m_ripples.dispatch(1, lines);
    Vkm::OpenGL::memoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

    m_ripplesColumns.setUniform1i("u_field", static_cast<int>(field));
    m_rows->bindImage(0, GL_READ_ONLY);
    m_fields->bindImage(1, GL_WRITE_ONLY);
    m_ripplesColumns.dispatch(lines, 1);
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);

    // The levels below, a dispatch each: the driver's own mip build costs more.
    m_ripplesDown.setUniform1i("u_field", static_cast<int>(field));
    m_fields->bindSlot(GLBindings::WaterTextureSlots::RIPPLES_ABOVE);
    for (uint32_t level = 1; level < m_fields->shape().levels; ++level) {
        const uint32_t size = static_cast<uint32_t>(RIPPLE_FIELD_SIZE >> level);
        m_ripplesDown.setUniform1i("u_above", level - 1);
        m_fields->bindImage(0, GL_WRITE_ONLY, level);
        m_ripplesDown.dispatch(Groups::covering(size, Groups::IMAGE), Groups::covering(size, Groups::IMAGE));
        Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    }
}

void GLWater::captureShore(const RenderView& view, const Shore& shore, const WaterDrawing& drawing) {
    m_capturesDue += view.frameSeconds * CAPTURE_RATE;
    if (m_shoreArea.w > 0.0f && m_capturesDue < 1.0f && view.frameSeconds > 0.0f) return;
    m_capturesDue = 0.0f;

    makeShoreTextures();
    const ShoreSquare square = shoreSquare(view, shore);
    gatherShoreObjects(*view.objects, square, drawing.mirror);
    drawShoreHeight(square, shore);
    drawShoreDepths(square, shore, drawing);
    measureShore(square, shore);
}

void GLWater::makeShoreTextures() {
    if (m_half) return;
    m_height     = shoreTexture("water_shore_height", GL_R16F, SHORE_WATER);
    m_under      = shoreTexture("water_shore_under", GL_R16F);
    m_underDepth = shoreTexture("water_shore_depth", GL_DEPTH_COMPONENT24);
    m_over       = shoreTexture("water_shore_over", GL_R16F);
    m_overDepth  = shoreTexture("water_shore_over_depth", GL_DEPTH_COMPONENT24);
    m_half       = shoreTexture("water_shore_half", GL_R32F);
    m_shore      = shoreTexture("water_shore", GL_R16F);
    m_underTarget.attach(GL_COLOR_ATTACHMENT0, *m_under);
    m_underTarget.attach(GL_DEPTH_ATTACHMENT, *m_underDepth);
    m_underTarget.setDrawBuffer(GL_COLOR_ATTACHMENT0);
    m_overTarget.attach(GL_COLOR_ATTACHMENT0, *m_over);
    m_overTarget.attach(GL_DEPTH_ATTACHMENT, *m_overDepth);
    m_overTarget.setDrawBuffer(GL_COLOR_ATTACHMENT0);
}

GLWater::ShoreSquare GLWater::shoreSquare(const RenderView& view, const Shore& shore) {
    // The square, ahead of the eye on the XZ plane, snapped to whole texels so it never swims.
    const glm::vec3 eye     = view.camera.position;
    const glm::vec3 forward = -glm::vec3(view.camera.invView[2]);
    glm::vec2 ahead = glm::vec2(forward.x, forward.z);
    if (glm::length(ahead) > 1e-3f) ahead = glm::normalize(ahead);
    const glm::vec2 aimed  = glm::vec2(eye.x, eye.z) + SHORE_AHEAD * SHORE_EDGE * ahead;
    const glm::vec2 middle = glm::round(aimed / SHORE_TEXEL) * SHORE_TEXEL;
    const float half = 0.5f * SHORE_EDGE;

    // Between the highest the water reaches and SHORE_DEPTH under its lowest.
    ShoreSquare square;
    const float reach = shore.waves * view.lists.waves.surface.maxDisplacement().y;
    square.middle = middle;
    square.top    = shore.level + reach;
    square.bottom = shore.level - reach - SHORE_DEPTH;
    square.area   = glm::vec4(middle.x - half, middle.y + half, SHORE_EDGE, 1.0f);
    return square;
}

void GLWater::gatherShoreObjects(
    const RenderObjects& objects,
    const ShoreSquare& square,
    const GLAssetMirror& mirror
) {
    // No water and no cut-outs: the shore reads no texture, so it would take a cut-out's card for solid.
    const float half = 0.5f * SHORE_EDGE;
    const glm::vec2 middle = square.middle;
    m_shoreObjects.clear();
    for (const uint32_t object : objects.scene) {
        const Math::AABB& box = objects.bounds[object];
        if (box.max.x < middle.x - half || box.min.x > middle.x + half) continue;
        if (box.max.z < middle.y - half || box.min.z > middle.y + half) continue;
        if (box.max.y < square.bottom || box.min.y > square.top) continue;
        if (objects.draws[object].water != 0) continue;
        const GLMaterial* material = mirror.getMaterial(objects.draws[object].material);
        if (material && material->type() == MaterialType::AlphaMask) continue;
        m_shoreObjects.push_back(object);
    }
}

glm::mat4 GLWater::shoreLook(const ShoreSquare& square) const {
    // Over the tops too, as one over the water says that the surface is inside of what stands there.
    float top = square.top;
    for (const uint32_t object : m_shoreObjects) top = std::max(top, m_objects->bounds[object].max.y);
    top += SHORE_ROOM;

    // Screen up toward -Z: row 0 is the square's most Z.
    const float half = 0.5f * SHORE_EDGE;
    const glm::vec3 above = glm::vec3(square.middle.x, top, square.middle.y);
    const glm::vec3 down  = glm::vec3(0.0f, -1.0f, 0.0f);
    const glm::mat4 look = glm::lookAt(above, above + down, glm::vec3(0.0f, 0.0f, -1.0f));
    return glm::ortho(-half, half, -half, half, 0.0f, top - square.bottom) * look;
}

void GLWater::drawShoreHeight(const ShoreSquare& square, const Shore& shore) {
    const uint32_t waterGroups = Groups::covering(static_cast<uint32_t>(SHORE_WATER), Groups::IMAGE);
    m_shoreWater.setUniform4fv("u_area", square.area);
    m_shoreWater.setUniform1f("u_share", shore.waves);
    m_height->bindImage(0, GL_WRITE_ONLY);
    m_shoreWater.dispatch(waterGroups, waterGroups);
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
}

void GLWater::drawShoreDepths(const ShoreSquare& square, const Shore& shore, const WaterDrawing& drawing) {
    const bool drawn = !m_shoreObjects.empty();
    if (drawn) {
        const BatchSource source{*m_objects, drawing.mirror, drawing.stream, drawing.skinPalette.count()};
        m_shoreBatcher.buildGrouped(m_shoreObjects, source);
        drawing.objects.bind();
        drawing.skinPalette.bind();
        m_height->bindSlot(GLBindings::WaterTextureSlots::SHORE_WATER);
    }

    // The depth looks down in the shadow convention: under the water it keeps the least depth, the topmost thing; over it the most, the lowest.
    const glm::mat4 shoreVP = GLDepth::shadowProjection(shoreLook(square));
    for (Vkm::OpenGL::Shader* program : {&m_shoreDraw, &m_shoreDrawSkinned}) {
        program->setUniformMatrix4fv("u_shoreVP", shoreVP);
        program->setUniform1f("u_level", shore.level);
        program->setUniform4fv("u_area", square.area);
    }
    Vkm::OpenGL::setViewport(0, 0, SHORE_SIZE, SHORE_SIZE);
    for (const bool over : {false, true}) {
        Vkm::OpenGL::FrameBuffer& target = over ? m_overTarget : m_underTarget;
        target.bind();
        target.clearColor(0, glm::vec4(SHORE_NOTHING, 0.0f, 0.0f, 0.0f));
        target.clearDepth(over ? GLDepth::FARTHEST_CLEAR : GLDepth::SHADOW_CLEAR);
        if (!drawn) continue;
        Vkm::OpenGL::setDepthFunc(over ? GLDepth::FARTHEST_TEST : GLDepth::SHADOW_TEST);
        m_shoreDraw.setUniform1i("u_drawOver", over ? 1 : 0);
        m_shoreDrawSkinned.setUniform1i("u_drawOver", over ? 1 : 0);
        const std::vector<InstanceDraw>& draws = m_shoreBatcher.draws();
        for (size_t d = 0; d < draws.size(); ++d) {
            // Runs of any material, as the shore reads none.
            InstanceDraw draw = draws[d];
            while (d + 1 < draws.size() && joins(draw, draws[d + 1])) draw.count += draws[++d].count;
            (draw.skinned ? m_shoreDrawSkinned : m_shoreDraw).bind();
            m_shoreBatcher.draw(draw);
        }
    }
}

void GLWater::measureShore(const ShoreSquare& square, const Shore& shore) {
    // The distances, a row then a column at a time.
    const int wanted      = static_cast<int>(std::ceil(SHORE_REACH * shore.waterline / SHORE_TEXEL));
    const int reachTexels = std::clamp(wanted, 1, SHORE_MOST);
    const uint32_t groups = Groups::covering(static_cast<uint32_t>(SHORE_SIZE), Groups::IMAGE);
    m_shoreRows.setUniform1f("u_texel", SHORE_TEXEL);
    m_shoreRows.setUniform1i("u_reach", reachTexels);
    m_under->bindSlot(GLBindings::WaterTextureSlots::SHORE_UNDER);
    m_over->bindSlot(GLBindings::WaterTextureSlots::SHORE_OVER);
    m_half->bindImage(0, GL_WRITE_ONLY);
    m_shoreRows.dispatch(groups, groups);
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);

    m_shoreColumns.setUniform1f("u_texel", SHORE_TEXEL);
    m_shoreColumns.setUniform1i("u_reach", reachTexels);
    m_half->bindSlot(GLBindings::WaterTextureSlots::SHORE_ROWS);
    m_shore->bindImage(0, GL_WRITE_ONLY);
    m_shoreColumns.dispatch(groups, groups);
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);

    m_shoreArea = glm::vec4(glm::vec3(square.area), static_cast<float>(reachTexels) * SHORE_TEXEL);
}

} // namespace Vkm::Engine

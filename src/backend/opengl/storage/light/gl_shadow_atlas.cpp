#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "storage/light/gl_shadow_atlas.h"

#include <algorithm>
#include <utility>

#include <glm/ext/scalar_integer.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/sampler.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "io/project/render_settings.h"
#include "resource/asset/texture_asset.h"
#include "system/render/render_limits.h"

namespace Vkm::Engine {

namespace {

// The 2D atlas is COLUMNS x ROWS square blocks, each the largest tile across, half a sun layer's edge; smaller tiles are its power-of-two quarters. Six: the sun's movers' tiles and the spots'.
constexpr uint32_t SHADOW_ATLAS_COLUMNS = 3;
constexpr uint32_t SHADOW_ATLAS_ROWS    = 2;

constexpr uint32_t MIN_SUN_LAYER_RES = 4 * SHADOW_ATLAS_MIN_TILE_RES;  ///< The floor for a sun layer's edge, so half the largest tile is still a tile.

constexpr uint32_t SUN_LAYERS_SIDE = 2;  ///< How many cascades' sun layers a side of their texture holds.
static_assert(SUN_LAYERS_SIDE * SUN_LAYERS_SIDE >= NUM_CASCADES, "A sun layer a cascade");

void depthOnly(Vkm::OpenGL::FrameBuffer& target) {
    target.setDrawBuffer(GL_NONE);
    target.setReadBuffer(GL_NONE);
}

} // namespace

static_assert(
    SHADOW_ATLAS_COLUMNS * SHADOW_ATLAS_ROWS >= MAX_SHADOW_CASTERS_2D,
    "Shadow atlas too small to hold MAX_SHADOW_CASTERS_2D of its largest tiles"
);

namespace {

constexpr bool builds(uint32_t edge) {
    const bool powerOfTwo = edge != 0 && (edge & (edge - 1)) == 0;  // glm::isPowerOfTwo is not constexpr
    return powerOfTwo && edge >= MIN_SUN_LAYER_RES
        && SHADOW_ATLAS_COLUMNS * (edge / 2) <= MAX_TEXTURE_EDGE;
}

constexpr bool buildsEvery() {
    for (const uint32_t edge : RenderSettings::SHADOW_RESOLUTIONS) {
        if (!builds(edge)) return false;
    }
    return true;
}

static_assert(buildsEvery(), "every RenderSettings::SHADOW_RESOLUTIONS makes an atlas");

} // namespace

std::unique_ptr<Vkm::OpenGL::Texture> GLShadowAtlas::depthMap(
    const char* name,
    uint32_t width,
    uint32_t height
) {
    // Read filtered and clamped: the library's default sampling.
    return std::make_unique<Vkm::OpenGL::Texture>(
        name,
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, GL_DEPTH_COMPONENT24, width, height}
    );
}

Vkm::OpenGL::Sampling GLShadowAtlas::comparing() {
    Vkm::OpenGL::Sampling read;
    read.compare = GLDepth::SHADOW_COMPARE;
    return read;
}

GLShadowAtlas::GLShadowAtlas()  = default;
GLShadowAtlas::~GLShadowAtlas() = default;

void GLShadowAtlas::init(uint32_t layerRes) {
    VKM_ASSERT(
        builds(layerRes),
        "A sun layer %u texels across is no RenderSettings::SHADOW_RESOLUTIONS",
        layerRes
    );
    if (m_atlas2D && sunLayerResolution() == layerRes) return;

    m_tileRes = layerRes / 2;

    const uint32_t atlasW = SHADOW_ATLAS_COLUMNS * m_tileRes;
    const uint32_t atlasH = SHADOW_ATLAS_ROWS * m_tileRes;

    m_atlas2D = depthMap("shadow_atlas_2d", atlasW, atlasH);
    // A new texture holds nothing: every tile is placed and drawn before it is trusted.
    m_tileSignature.assign(SHADOW_TILES_2D, 0);
    m_tiles.assign(SHADOW_TILES_2D, TileRect{});

    // A bound sampler replaces every sampling parameter of its unit, so it carries the atlas's filtering and clamp. It outlives a resize.
    if (!m_cmpSampler) {
        // The cubes are compared alike, clamped on the third axis too, which a cube lookup can reach at an edge.
        m_cmpSampler = std::make_unique<Vkm::OpenGL::Sampler>("shadow_compare", comparing());
    }

    // Made when first drawn into (beginSunLayer).
    m_sunLayers.reset();

    m_fbo2D.bind();
    m_fbo2D.attach(GL_DEPTH_ATTACHMENT, *m_atlas2D);
    m_fbo2D.setDrawBuffer(GL_NONE);
    m_fbo2D.setReadBuffer(GL_NONE);
    if (!m_fbo2D.isComplete()) {
        LOG_ERROR("GLShadowAtlas 2D framebuffer incomplete (%ux%u)", atlasW, atlasH);
    }
    // Cleared to the far plane, so an undrawn tile reads as lit. The cubes likewise.
    Vkm::OpenGL::setDepthWrite(true);
    Vkm::OpenGL::setViewport(0, 0, static_cast<int32_t>(atlasW), static_cast<int32_t>(atlasH));
    m_fbo2D.clearDepth(GLDepth::SHADOW_CLEAR);

    // Until a point light draws, one texel stands in for the cubes: the driver checks a depth texture is behind every declared shadow sampler.
    if (!m_cubes) {
        const Vkm::OpenGL::TextureShape texel = {GL_TEXTURE_CUBE_MAP_ARRAY, GL_DEPTH_COMPONENT24, 1, 1, 1, 1};
        m_cubes = std::make_unique<Vkm::OpenGL::Texture>("shadow_cubes", texel);
    }
}

void GLShadowAtlas::makeCubes() {
    const uint32_t side  = SHADOW_CUBE_RES;
    const uint32_t cubes = MAX_SHADOW_CASTERS_CUBE;
    m_cubes = std::make_unique<Vkm::OpenGL::Texture>(
        "shadow_cubes",
        Vkm::OpenGL::TextureShape{GL_TEXTURE_CUBE_MAP_ARRAY, GL_DEPTH_COMPONENT24, side, side, cubes, 1}
    );
    m_faceSignature.assign(MAX_SHADOW_CASTERS_CUBE * 6, 0);

    // Cleared to the far plane, so a face no light has drawn reads as lit. The draw and read buffers set once persist.
    m_fboCube.bind();
    m_fboCube.setDrawBuffer(GL_NONE);
    m_fboCube.setReadBuffer(GL_NONE);
    Vkm::OpenGL::setViewport(
        0,
        0,
        static_cast<int32_t>(SHADOW_CUBE_RES),
        static_cast<int32_t>(SHADOW_CUBE_RES)
    );
    for (int layer = 0; layer < static_cast<int>(MAX_SHADOW_CASTERS_CUBE); ++layer) {
        for (int face = 0; face < 6; ++face) {
            m_fboCube.attachLayer(GL_DEPTH_ATTACHMENT, *m_cubes, 0, layer * 6 + face);
            m_fboCube.clearDepth(GLDepth::SHADOW_CLEAR);
        }
    }
}

bool GLShadowAtlas::layout(const std::vector<uint32_t>& sizes) {
    if (sizes.size() > m_tiles.size()) return false;
    for (const uint32_t size : sizes) {
        if (!glm::isPowerOfTwo(size) || size < SHADOW_ATLAS_MIN_TILE_RES || size > m_tileRes) return false;
    }

    // Largest first, then by slot, each into the smallest spare square that holds it, split into quarters until it fits.
    m_order.resize(sizes.size());
    for (uint32_t i = 0; i < m_order.size(); ++i) m_order[i] = i;
    std::sort(m_order.begin(), m_order.end(), [&](uint32_t a, uint32_t b) {
        return sizes[a] != sizes[b] ? sizes[a] > sizes[b] : a < b;
    });

    m_spare.clear();
    for (uint32_t by = 0; by < SHADOW_ATLAS_ROWS; ++by) {
        for (uint32_t bx = 0; bx < SHADOW_ATLAS_COLUMNS; ++bx) {
            m_spare.push_back({bx * m_tileRes, by * m_tileRes, m_tileRes});
        }
    }
    m_placed.assign(m_tiles.size(), TileRect{});
    for (const uint32_t slot : m_order) {
        const uint32_t size = sizes[slot];
        auto best = m_spare.end();
        for (auto it = m_spare.begin(); it != m_spare.end(); ++it) {
            if (it->size >= size && (best == m_spare.end() || it->size < best->size)) best = it;
        }
        if (best == m_spare.end()) return false;
        TileRect square = *best;
        m_spare.erase(best);
        while (square.size > size) {
            const uint32_t half = square.size / 2;
            m_spare.push_back({square.x + half, square.y, half});
            m_spare.push_back({square.x, square.y + half, half});
            m_spare.push_back({square.x + half, square.y + half, half});
            square.size = half;
        }
        m_placed[slot] = square;
    }

    for (size_t slot = 0; slot < m_tiles.size(); ++slot) {
        if (m_placed[slot] != m_tiles[slot]) m_tileSignature[slot] = 0;
    }
    m_tiles.swap(m_placed);
    return true;
}

void GLShadowAtlas::begin2D() const {
    m_fbo2D.bind();
    Vkm::OpenGL::setViewport(
        0,
        0,
        static_cast<int32_t>(SHADOW_ATLAS_COLUMNS * m_tileRes),
        static_cast<int32_t>(SHADOW_ATLAS_ROWS * m_tileRes)
    );
}

void GLShadowAtlas::clearRect(
    Vkm::OpenGL::FrameBuffer& target,
    uint32_t x,
    uint32_t y,
    uint32_t width,
    uint32_t height
) {
    const int32_t left = static_cast<int32_t>(x);
    const int32_t foot = static_cast<int32_t>(y);
    const int32_t wide = static_cast<int32_t>(width);
    const int32_t tall = static_cast<int32_t>(height);
    Vkm::OpenGL::setViewport(left, foot, wide, tall);
    // Scissored: neighbors may hold a picture from an earlier frame that nothing redraws this frame.
    Vkm::OpenGL::setScissor(left, foot, wide, tall);
    Vkm::OpenGL::setScissorTest(true);
    target.clearDepth(GLDepth::SHADOW_CLEAR);
    Vkm::OpenGL::setScissorTest(false);
}

void GLShadowAtlas::beginTile(uint32_t slot, uint64_t signature) {
    const bool placed = slot < m_tiles.size() && m_tiles[slot].size > 0;
    VKM_ASSERT(placed, "Shadow tile %u is drawn into, but layout() placed none", slot);
    if (!placed) return;
    m_tileSignature[slot] = signature;
    const TileRect& tile = m_tiles[slot];
    clearRect(m_fbo2D, tile.x, tile.y, tile.size, tile.size);
}

void GLShadowAtlas::makeHeights(
    const char* name,
    std::unique_ptr<Vkm::OpenGL::Texture>& heights,
    Vkm::OpenGL::FrameBuffer& target
) {
    if (heights) return;
    Vkm::OpenGL::Sampling wrapped;
    wrapped.wrapS = GL_REPEAT;
    wrapped.wrapT = GL_REPEAT;
    heights = std::make_unique<Vkm::OpenGL::Texture>(
        name,
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, GL_DEPTH_COMPONENT24, OPEN_SKY_RES, OPEN_SKY_RES},
        wrapped
    );
    target.attach(GL_DEPTH_ATTACHMENT, *heights);
    depthOnly(target);
    // Bound before anything is copied into the map: a driver may take tens of milliseconds to bind one for drawing that it knows only as copied into.
    target.bind();
}

void GLShadowAtlas::makeLayers(uint32_t layer) {
    // Read only where the plan drew (ShadowUBOData::layerCount and openSky), so nothing clears them whole.
    if (layer == OPEN_SKY_LAYER) {
        makeHeights("shadow_open_sky", m_openSky, m_fboOpenSky);
        return;
    }
    if (m_sunLayers) return;
    const uint32_t side = SUN_LAYERS_SIDE * sunLayerResolution();
    m_sunLayers = depthMap("shadow_sun_layers", side, side);
    m_fboSunLayers.attach(GL_DEPTH_ATTACHMENT, *m_sunLayers);
    depthOnly(m_fboSunLayers);
    m_sunLayers->bindSlot(GLBindings::ShadowTextureSlots::SUN_LAYERS);
    m_cmpSampler->bindSlot(GLBindings::ShadowTextureSlots::SUN_LAYERS);
}

void GLShadowAtlas::beginSunLayer(
    uint32_t layer,
    const SunLayerRect& rect,
    const std::vector<SunLayerRect>& stale
) {
    makeLayers(layer);
    const bool open = layer == OPEN_SKY_LAYER;
    Vkm::OpenGL::FrameBuffer& target = open ? m_fboOpenSky : m_fboSunLayers;
    target.bind();
    const uint32_t left = open ? 0 : sunLayerResolution() * (layer % SUN_LAYERS_SIDE);
    const uint32_t foot = open ? 0 : sunLayerResolution() * (layer / SUN_LAYERS_SIDE);
    const auto clear = [&](const SunLayerRect& place) {
        clearRect(target, left + place.x, foot + place.y, place.width, place.height);
    };
    if (open) m_moversSignature = 0;
    if (stale.empty()) {
        clear(rect);
        return;
    }
    glm::uvec2 from(~0u);
    glm::uvec2 to(0u);
    for (const SunLayerRect& place : stale) {
        clear(place);
        from = glm::min(from, glm::uvec2(place.x, place.y));
        to   = glm::max(to, glm::uvec2(place.x + place.width, place.y + place.height));
    }
    Vkm::OpenGL::setViewport(
        static_cast<int32_t>(left + rect.x),
        static_cast<int32_t>(foot + rect.y),
        static_cast<int32_t>(rect.width),
        static_cast<int32_t>(rect.height)
    );
    // Past the stale places the layer is right as it is.
    Vkm::OpenGL::setScissor(
        static_cast<int32_t>(left + from.x),
        static_cast<int32_t>(foot + from.y),
        static_cast<int32_t>(to.x - from.x),
        static_cast<int32_t>(to.y - from.y)
    );
    Vkm::OpenGL::setScissorTest(true);
}

void GLShadowAtlas::beginMovers(uint64_t signature) {
    makeHeights("shadow_open_sky_movers", m_moversOver, m_fboMovers);
    m_moversOver->copyFrom(*m_openSky, 0, 0, 0, 1);
    m_moversSignature = signature;
    m_fboMovers.bind();
}

void GLShadowAtlas::drawMoversIn(const SunLayerRect& rect) {
    Vkm::OpenGL::setViewport(
        static_cast<int32_t>(rect.x),
        static_cast<int32_t>(rect.y),
        static_cast<int32_t>(rect.width),
        static_cast<int32_t>(rect.height)
    );
}

void GLShadowAtlas::releaseSunLayers(GLSpentTextures& spent) {
    spent.retire(m_sunLayers);
}

void GLShadowAtlas::releaseOpenSky(GLSpentTextures& spent) {
    m_moversSignature = 0;
    spent.retire(m_openSky);
    spent.retire(m_moversOver);
}

glm::vec4 GLShadowAtlas::sunLayerUV(uint32_t layer) {
    if (layer == OPEN_SKY_LAYER) return glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
    const float share = 1.0f / static_cast<float>(SUN_LAYERS_SIDE);
    return glm::vec4(
        static_cast<float>(layer % SUN_LAYERS_SIDE) * share,
        static_cast<float>(layer / SUN_LAYERS_SIDE) * share,
        share,
        share
    );
}

bool GLShadowAtlas::tileShows(uint32_t slot, uint64_t signature) const {
    return slot < m_tileSignature.size() && signature != 0 && m_tileSignature[slot] == signature;
}

bool GLShadowAtlas::faceShows(uint32_t slot, uint32_t face, uint64_t signature) const {
    const size_t index = static_cast<size_t>(slot) * 6 + face;
    return index < m_faceSignature.size() && signature != 0 && m_faceSignature[index] == signature;
}

void GLShadowAtlas::invalidate() {
    std::fill(m_tileSignature.begin(), m_tileSignature.end(), 0);
    std::fill(m_faceSignature.begin(), m_faceSignature.end(), 0);
}

void GLShadowAtlas::beginCubeFace(uint32_t slot, uint32_t face, uint64_t signature) {
    VKM_ASSERT(
        slot < MAX_SHADOW_CASTERS_CUBE,
        "Shadow cube %u is past the array's %u",
        slot,
        MAX_SHADOW_CASTERS_CUBE
    );
    if (slot >= MAX_SHADOW_CASTERS_CUBE) return;
    if (m_faceSignature.empty()) makeCubes();
    m_faceSignature[static_cast<size_t>(slot) * 6 + face] = signature;
    m_fboCube.bind();
    m_fboCube.attachLayer(GL_DEPTH_ATTACHMENT, *m_cubes, 0, static_cast<int>(slot * 6 + face));
    Vkm::OpenGL::setViewport(
        0,
        0,
        static_cast<int32_t>(SHADOW_CUBE_RES),
        static_cast<int32_t>(SHADOW_CUBE_RES)
    );
    m_fboCube.clearDepth(GLDepth::SHADOW_CLEAR);
}

void GLShadowAtlas::bind2D(uint32_t unit) const {
    if (!m_atlas2D) return;
    m_atlas2D->bindSlot(unit);
    m_cmpSampler->bindSlot(unit);
    // Until there is a sun layer or a rain, the atlas stands in for what they draw, unread: the driver checks that every declared sampler has a texture behind it.
    (m_sunLayers ? *m_sunLayers : *m_atlas2D).bindSlot(GLBindings::ShadowTextureSlots::SUN_LAYERS);
    m_cmpSampler->bindSlot(GLBindings::ShadowTextureSlots::SUN_LAYERS);
    const Vkm::OpenGL::Texture* heights = m_moversSignature != 0 ? m_moversOver.get() : m_openSky.get();
    (heights ? *heights : *m_atlas2D).bindSlot(GLBindings::WeatherTextureSlots::OPEN_SKY);
}

void GLShadowAtlas::bind2DRaw(uint32_t unit) const {
    if (m_atlas2D) m_atlas2D->bindSlot(unit);
}

void GLShadowAtlas::bindCubes(uint32_t unit) const {
    if (!m_cubes) return;
    m_cubes->bindSlot(unit);
    m_cmpSampler->bindSlot(unit);

}

glm::vec2 GLShadowAtlas::tileCorner(uint32_t slot) const {
    VKM_ASSERT(slot < m_tiles.size(), "Shadow tile %u is read, but layout() placed none", slot);
    return slot < m_tiles.size() ? glm::vec2(m_tiles[slot].x, m_tiles[slot].y) : glm::vec2(0.0f);
}

glm::vec4 GLShadowAtlas::tileUV(uint32_t slot) const {
    VKM_ASSERT(slot < m_tiles.size(), "Shadow tile %u is read, but layout() placed none", slot);
    if (slot >= m_tiles.size() || m_tiles[slot].size == 0) return glm::vec4(0.0f);
    const float wide    = static_cast<float>(SHADOW_ATLAS_COLUMNS * m_tileRes);
    const float tall    = static_cast<float>(SHADOW_ATLAS_ROWS * m_tileRes);
    const TileRect tile = m_tiles[slot];
    return glm::vec4(
        static_cast<float>(tile.x) / wide,
        static_cast<float>(tile.y) / tall,
        static_cast<float>(tile.size) / wide,
        static_cast<float>(tile.size) / tall
    );
}

} // namespace Vkm::Engine

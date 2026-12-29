#include "offline/gl_clouds.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader_base.h"

#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "convention/gl_sun_step.h"
#include "frame/gl_weather.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t TILE_SIZE = 128;  // The edge of the tiles a dome is drawn in, in texels.

static_assert(static_cast<int>(GLWeather::CLOUD_TILE) % static_cast<int>(GLClouds::BODY_TILE) == 0, "the cover's map holds the clouds' body too, so the body repeats whole in it");

// In meters.
constexpr double DRIFT_STEP = 30.0;   // The clouds' foot and top drift apart in a dome by a third of a degree at most.
constexpr double LIGHT_STEP = 100.0;  // Changes their light on the world by a hundredth, about the least that an eye can tell.

constexpr float DARK_STEP = 0.01f;  // Of Clouds::dark, which changes that light by a hundredth too.

// The meters of the job.
constexpr uint8_t NOISE_METER = 0;
constexpr uint8_t DOME_METER  = 1;

Vkm::OpenGL::Sampling repeated(GLenum wrapT) {
    Vkm::OpenGL::Sampling sampling;
    sampling.wrapS = GL_REPEAT;
    sampling.wrapT = wrapT;
    sampling.wrapR = GL_REPEAT;
    return sampling;
}

// A texel of the dome is then about two pixels wide, as clouds are soft.
uint32_t domeSizeFor(uint32_t height) {
    return 2 * height < GLClouds::DOME_MOST ? GLClouds::DOME_LEAST : GLClouds::DOME_MOST;
}

// Whether @p b is another sky than @p a, of which the clouds may have drifted by @p drift.
bool differ(const CloudSky& a, const CloudSky& b, double drift) {
    return a.clouds.cover != b.clouds.cover || glm::distance(a.past(), b.past()) > drift || sunStep(a.toLight) != sunStep(b.toLight);
}

} // namespace

GLClouds::GLClouds()
    : m_coverShader("offline/clouds/cover")
    , m_bodyShader("offline/clouds/body")
    , m_edgeShader("offline/clouds/edge")
    , m_domeShader("offline/clouds/dome") {}

GLClouds::~GLClouds() = default;

void GLClouds::follow(const CloudSky& sky, uint32_t height, float seconds, GLSpentTextures& spent) {
    m_sky  = sky;
    m_fade = std::min(m_fade + seconds / FADE_SECONDS, 1.0f);
    if (const uint32_t edge = domeSizeFor(height); edge != m_sizes.dome) resize(edge, spent);

    const bool clear = sky.clouds.cover <= 0.0f;
    if (clear) m_back = CLEAR;
    const bool ready = clear ? m_to != CLEAR : m_back != CLEAR && m_tiles == tiles();
    if (ready && m_fade >= 1.0f) {
        m_from  = m_to;
        m_to    = m_back;
        m_back  = CLEAR;
        m_fade  = m_shown ? 0.0f : 1.0f;
        m_shown = true;
    }
    m_shown = m_shown || clear;
    if (m_to != CLEAR) countLight();
    if (clear) {
        if (m_fade >= 1.0f) release(spent);
        return;
    }
    if (m_back == CLEAR && isDue()) {
        const bool fading = m_fade < 1.0f;
        m_back = 0;
        while (m_back == m_to || (fading && m_back == m_from)) ++m_back;
        m_drawnFor[static_cast<size_t>(m_back)] = m_sky;
        m_tiles = 0;
    }
}

void GLClouds::release(GLSpentTextures& spent) {
    if (!m_maps) return;
    for (auto* texture : {&m_maps->cover, &m_maps->body, &m_maps->edge, &m_maps->domes}) spent.add(std::move(*texture));
    m_maps.reset();
    m_noise = 0;
}

void GLClouds::resize(uint32_t edge, GLSpentTextures& spent) {
    m_sizes.dome = edge;
    if (!m_maps) return;
    spent.add(std::move(m_maps->domes));
    m_maps->domes = domesOf(edge);
    const bool shown = m_to != CLEAR;
    arrive();
    m_to = CLEAR;
    if (!shown) return;
    m_back        = 0;
    m_drawnFor[0] = m_sky;
    m_tiles       = 0;
    run(tiles());
}

bool GLClouds::isDue() const {
    return !m_shown || m_to == CLEAR || differ(m_drawnFor[static_cast<size_t>(m_to)], m_sky, DRIFT_STEP);
}

void GLClouds::countLight() {
    CloudSky shown = m_drawnFor[static_cast<size_t>(m_to)];
    shown.clouds.dark = m_sky.clouds.dark;  // The rain darkens the clouds of a dome that is drawn, too.

    const bool closed = m_litBy.clouds.closed() >= 1.0f && shown.clouds.closed() >= 1.0f;
    const bool darker = std::abs(m_litBy.clouds.dark - shown.clouds.dark) > DARK_STEP;
    if (!darker && (closed || !differ(m_litBy, shown, LIGHT_STEP))) return;
    m_litBy = shown;
    ++m_lights;
}

uint32_t GLClouds::tiles() const {
    const uint32_t across = m_sizes.dome / TILE_SIZE;
    return across * across;
}

std::optional<FrameJob::Piece> GLClouds::next() {
    if (m_back == CLEAR || m_tiles == tiles()) return std::nullopt;
    if (m_noise < m_sizes.slices()) return FrameJob::Piece{NOISE_METER, 1, true};
    return FrameJob::Piece{DOME_METER, 1, true};
}

uint64_t GLClouds::run(uint64_t most) {
    if (!m_maps) m_maps = mapsOf(m_sizes);
    uint64_t count = 1;
    if (m_noise < m_sizes.slices()) {
        drawNoise(*m_maps, m_sizes, m_noise++);
    } else {
        // From all over the dome in turn, as the tiles of one stretch of sky cost alike: a frame then takes its share of the dear ones.
        constexpr uint32_t STRIDE = 97;
        const uint32_t across     = m_sizes.dome / TILE_SIZE;
        count = std::min<uint64_t>(most, tiles() - m_tiles);
        for (uint64_t i = 0; i < count; ++i) {
            const uint32_t place = m_tiles++ * STRIDE % tiles();
            drawTile(*m_maps, m_drawnFor[static_cast<size_t>(m_back)], m_back, TILE_SIZE * glm::uvec2(place % across, place / across));
        }
    }
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    return count;
}

GLClouds::Maps GLClouds::mapsOf(const Sizes& sizes) {
    return {
        {"cloud_cover", {GL_TEXTURE_2D, GL_RGBA8, sizes.cover, sizes.cover}, repeated(GL_REPEAT)},
        {"cloud_body", {GL_TEXTURE_3D, GL_R8, sizes.bodyWidth, sizes.bodyHeight, sizes.bodyWidth}, repeated(GL_CLAMP_TO_EDGE)},
        {"cloud_edge", {GL_TEXTURE_3D, GL_R8, sizes.edge, sizes.edge, sizes.edge}, repeated(GL_REPEAT)},
        domesOf(sizes.dome),
    };
}

Vkm::OpenGL::Texture GLClouds::domesOf(uint32_t edge) {
    return {"cloud_domes", {GL_TEXTURE_2D_ARRAY, GL_RGB10_A2, edge, edge, DOMES}};
}

void GLClouds::drawNoise(const Maps& maps, const Sizes& sizes, uint32_t slice) {
    namespace Groups = GLBindings::ComputeGroups;
    if (slice < sizes.bodyHeight) {
        m_bodyShader.setUniform1i("u_slice", static_cast<int>(slice));
        maps.body.bindImage(0, GL_WRITE_ONLY);
        const uint32_t groups = Groups::covering(sizes.bodyWidth, Groups::IMAGE);
        m_bodyShader.dispatch(groups, groups);
    } else if (slice < sizes.bodyHeight + sizes.edge) {
        m_edgeShader.setUniform1i("u_slice", static_cast<int>(slice - sizes.bodyHeight));
        maps.edge.bindImage(0, GL_WRITE_ONLY);
        const uint32_t groups = Groups::covering(sizes.edge, Groups::IMAGE);
        m_edgeShader.dispatch(groups, groups);
    } else {
        maps.body.bindSlot(GLBindings::CloudTextureSlots::BODY);
        maps.cover.bindImage(0, GL_WRITE_ONLY);
        const uint32_t groups = Groups::covering(sizes.cover, Groups::IMAGE);
        m_coverShader.dispatch(groups, groups);
    }
}

void GLClouds::drawTile(const Maps& maps, const CloudSky& sky, int layer, const glm::ivec2& corner) {
    namespace Groups = GLBindings::ComputeGroups;
    m_domeShader.setUniform2iv("u_corner", corner);
    m_domeShader.setUniform1i("u_layer", layer);
    m_domeShader.setUniform4fv("u_drift", GLWeather::cloudDrift(sky.clouds.travel, sky.eye));
    m_domeShader.setUniform2fv("u_bodyDrift", glm::vec2(glm::fract(sky.past() / static_cast<double>(BODY_TILE))));
    m_domeShader.setUniform1f("u_cover", sky.clouds.cover);
    m_domeShader.setUniform1f("u_closed", sky.clouds.closed());
    m_domeShader.setUniform3fv("u_toLight", sky.toLight);
    maps.cover.bindSlot(GLBindings::CloudTextureSlots::COVER);
    maps.body.bindSlot(GLBindings::CloudTextureSlots::BODY);
    maps.edge.bindSlot(GLBindings::CloudTextureSlots::EDGE);
    maps.domes.bindImage(0, GL_WRITE_ONLY);
    const uint32_t groups = Groups::covering(TILE_SIZE, Groups::IMAGE);
    m_domeShader.dispatch(groups, groups);
}

void GLClouds::arrive() {
    m_from  = m_back = CLEAR;
    m_fade  = 1.0f;
    m_shown = false;
}

bool GLClouds::areChanging() const {
    if (m_sky.clouds.cover <= 0.0f) return m_maps.has_value();
    const auto fits = [this](int layer) {
        constexpr double HOWEVER_FAR = std::numeric_limits<double>::infinity();
        return layer != CLEAR && !differ(m_drawnFor[static_cast<size_t>(layer)], m_sky, HOWEVER_FAR);
    };
    return !fits(m_to) || (m_fade < 1.0f && !fits(m_from));
}

ShownClouds GLClouds::shown() const {
    const auto drawnFor = [this](int layer) { return layer == CLEAR ? Clouds{} : m_drawnFor[static_cast<size_t>(layer)].clouds; };
    const Clouds newest = drawnFor(m_to);
    const Clouds last   = drawnFor(m_from);
    return {newest, last, newest.cover != last.cover ? 1.0f - m_fade : 0.0f};
}

void GLClouds::warm() {
    const Sizes texels{1, 1, 1, 1, 1};
    const Maps maps = mapsOf(texels);
    for (uint32_t slice = 0; slice < texels.slices(); ++slice) drawNoise(maps, texels, slice);
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    drawTile(maps, {}, 0, {});
}

void GLClouds::set(Vkm::OpenGL::ShaderBase& shader, const glm::vec3& light, bool fades) const {
    const float to = fades ? m_fade : 1.0f;
    const auto dome = [this](int layer, float share) {
        if (layer == CLEAR || share <= 0.0f) return glm::vec4(0.0f, 0.0f, CLEAR, share);
        const glm::vec2 moved(m_sky.past() - m_drawnFor[static_cast<size_t>(layer)].past());
        return glm::vec4(moved, static_cast<float>(layer), share);
    };
    shader.setUniform4fv("u_cloudFrom", dome(m_from, 1.0f - to));
    shader.setUniform4fv("u_cloudTo", dome(m_to, to));
    shader.setUniform3fv("u_cloudLight", light);
    if (m_maps) m_maps->domes.bindSlot(GLBindings::CloudTextureSlots::DOMES);
}

void GLClouds::setNone(Vkm::OpenGL::ShaderBase& shader) {
    const glm::vec4 clear(0.0f, 0.0f, CLEAR, 0.0f);
    shader.setUniform4fv("u_cloudFrom", clear);
    shader.setUniform4fv("u_cloudTo", clear);
}

void GLClouds::bindCover() const {
    if (m_noise == m_sizes.slices()) m_maps->cover.bindSlot(GLBindings::CloudTextureSlots::COVER);
}

} // namespace Vkm::Engine

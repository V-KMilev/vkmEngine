#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "storage/light/gl_probe_array.h"

#include <algorithm>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_log/logger.h"

#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "resource/asset/texture_params.h"
#include "storage/light/gl_ibl.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t FACES       = 6;
constexpr uint64_t COLOR_BYTES = 8;  ///< A texel of the cubes: RGBA16F, the HDR format GL guarantees to draw into.
constexpr uint64_t DEPTH_BYTES = 4;

uint64_t cubeBytes(int side, uint32_t levels) {
    uint64_t texels = 0;
    for (uint32_t level = 0; level < levels; ++level) {
        const uint64_t edge = mipExtent(static_cast<uint32_t>(side), level);
        texels += edge * edge;
    }
    return texels * FACES * COLOR_BYTES;
}

} // namespace

GLProbeArray::GLProbeArray(const Shape& shape, GLSpentTextures& spent)
    : m_fbo(std::make_unique<Vkm::OpenGL::FrameBuffer>("probe_array.fbo"))
    , m_requested(shape)
    , m_spent(spent)
{
    m_fbo->setDrawBuffer(GL_COLOR_ATTACHMENT0);
    m_fbo->setReadBuffer(GL_COLOR_ATTACHMENT0);
    while (const std::optional<Step> next = nextStep()) step(next->bytes);
}

void GLProbeArray::request(const Shape& shape) {
    if (shape == m_requested) return;
    m_requested = shape;
    m_next      = {};
    m_copied    = 0;
}

std::optional<GLProbeArray::Step> GLProbeArray::nextStep() const {
    const int side = m_requested.resolution;
    const auto edge = static_cast<uint32_t>(side);
    const uint64_t layers     = static_cast<uint64_t>(m_requested.capacity) + 1;
    const uint64_t irradiance = cubeBytes(irradianceOf(side), 1);
    const uint64_t prefilter  = cubeBytes(prefilterOf(side), PREFILTER_MIPS);
    // A capture held at another resolution is replaced; none is made until a bake holds one.
    if (m_env.id() != 0 && m_env.width() != edge) {
        return Step{false, cubeBytes(side, mipChainLength(edge, edge)) + uint64_t{edge} * edge * DEPTH_BYTES};
    }
    // Asked after what is captured into, which steps toward a resolution since dropped may have replaced.
    if (m_cubes.shape == m_requested) return std::nullopt;
    if (m_next.irradiance.id() == 0) return Step{false, irradiance * layers};
    if (m_next.prefilter.id() == 0)  return Step{false, prefilter * layers};
    return Step{true, irradiance + prefilter};
}

uint64_t GLProbeArray::step(uint64_t most) {
    const std::optional<Step> next = nextStep();
    if (!next) return 0;
    uint64_t done = next->bytes;
    if (m_env.id() != 0 && m_env.width() != static_cast<uint32_t>(m_requested.resolution)) {
        makeCapture(m_requested.resolution);
        return done;
    }
    m_next.shape = m_requested;
    if (m_next.irradiance.id() == 0) {
        makeIrradiance(m_next);
        return done;
    }
    const uint32_t kept = copiesLayers() ? static_cast<uint32_t>(std::min(capacity(), m_requested.capacity)) : 0;
    if (m_next.prefilter.id() == 0) {
        makePrefilter(m_next);
    } else {
        const auto layers = static_cast<uint32_t>(std::clamp<uint64_t>(most / next->bytes, 1, kept - m_copied));
        copyLayers(m_cubes, m_next, m_copied, m_copied, layers);
        m_copied += layers;
        done = layers * next->bytes;
    }
    if (m_copied < kept) return done;

    m_spent.add(std::move(m_cubes.irradiance));
    m_spent.add(std::move(m_cubes.prefilter));
    m_cubes  = std::exchange(m_next, {});
    m_copied = 0;
    LOG_INFO(
        "Probe array allocated: %d layers and one staging @ res %d (prefilter %d/%d mips, irradiance %d)",
        capacity(),
        resolution(),
        prefilterSize(),
        PREFILTER_MIPS,
        irradianceSize()
    );
    return done;
}

void GLProbeArray::ensureCapture() {
    if (m_env.id() == 0) makeCapture(resolution());
}

void GLProbeArray::releaseCapture() {
    m_spent.add(std::move(m_env));
    m_spent.add(std::move(m_depth));
}

void GLProbeArray::makeCapture(int resolution) {
    releaseCapture();
    const auto side = static_cast<uint32_t>(resolution);
    m_env = Vkm::OpenGL::Texture(
        "probe_env",
        {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, side, side, 1, mipChainLength(side, side)},
        GLIBL::cubeSampling(mipChainLength(side, side))
    );
    // Shared capture depth for the six geometry captures.
    const Vkm::OpenGL::TextureShape depth = {GL_TEXTURE_2D, GLDepth::EYE_FORMAT, side, side};
    Vkm::OpenGL::Sampling nearest;
    nearest.minFilter = GL_NEAREST;
    nearest.magFilter = GL_NEAREST;
    m_depth           = Vkm::OpenGL::Texture("probe_depth", depth, nearest);
    m_fbo->attach(GL_DEPTH_ATTACHMENT, m_depth);
}

void GLProbeArray::makeIrradiance(Cubes& cubes) const {
    const auto side   = static_cast<uint32_t>(irradianceOf(cubes.shape.resolution));
    const auto layers = static_cast<uint32_t>(cubes.shape.capacity + 1);
    cubes.irradiance = Vkm::OpenGL::Texture(
        "probe_irradiance",
        {GL_TEXTURE_CUBE_MAP_ARRAY, GL_RGBA16F, side, side, layers, 1},
        GLIBL::cubeSampling(1)
    );
    drawFirst(cubes.irradiance);
    const std::vector<Sky> none(MAX_PROBES + 1, Sky(0.0f));
    const auto bytes = static_cast<uint32_t>(none.size() * sizeof(Sky));
    cubes.sky = std::make_unique<Vkm::OpenGL::Buffer>("probe_sky", bytes, none.data());
}

void GLProbeArray::makePrefilter(Cubes& cubes) const {
    const auto side   = static_cast<uint32_t>(prefilterOf(cubes.shape.resolution));
    const auto layers = static_cast<uint32_t>(cubes.shape.capacity + 1);
    cubes.prefilter = Vkm::OpenGL::Texture(
        "probe_prefilter",
        {GL_TEXTURE_CUBE_MAP_ARRAY, GL_RGBA16F, side, side, layers, PREFILTER_MIPS},
        GLIBL::cubeSampling(PREFILTER_MIPS)
    );
    drawFirst(cubes.prefilter);
}

void GLProbeArray::drawFirst(const Vkm::OpenGL::Texture& cubes) const {
    m_fbo->attachLayer(GL_COLOR_ATTACHMENT0, cubes, 0, 0);
    m_fbo->clearColor(0, glm::vec4(0.0f));
}

void GLProbeArray::bindSky() const {
    Vkm::OpenGL::bindRange(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::PROBE_SKY, m_cubes.sky->span());
}

void GLProbeArray::bindSkyToMeasure() const {
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::PROBE_SKY, m_cubes.sky->span());
}

void GLProbeArray::copyLayer(int from, int to) {
    copyLayers(m_cubes, m_cubes, static_cast<uint32_t>(from), static_cast<uint32_t>(to), 1);
}

void GLProbeArray::copyLayers(const Cubes& source, Cubes& target, uint32_t from, uint32_t to, uint32_t count) {
    target.irradiance.copyFrom(source.irradiance, 0, from * FACES, to * FACES, count * FACES);
    for (uint32_t level = 0; level < PREFILTER_MIPS; ++level) {
        target.prefilter.copyFrom(source.prefilter, level, from * FACES, to * FACES, count * FACES);
    }
    // The measure wrote the sky through the storage binding; a copy reads it as a buffer.
    Vkm::OpenGL::memoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    constexpr auto each = static_cast<uint32_t>(sizeof(Sky));
    target.sky->copyFrom(source.sky->span(from * each, count * each), to * each);
}

} // namespace Vkm::Engine

#include "offline/capture/gl_lamp_cubes.h"

#include <algorithm>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include "vkm_log/assert.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/cube_faces.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_spent_textures.h"
#include "base/math/frustum.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "frame/light/gl_shadow_shape.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_capture_lighting.h"
#include "offline/gl_fixed_world.h"
#include "storage/light/gl_shadow_atlas.h"
#include "io/project/render_settings.h"
#include "system/render/render_limits.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t FACES       = 6;
constexpr uint64_t TEXEL_BYTES = 4;  ///< Of GL_DEPTH_COMPONENT24, as a driver lays it out.

static_assert(FACES * Config::MAX_LIGHTS <= 2048, "OpenGL 4.5 promises an array no more layers than a cube for every light takes");

} // namespace

GLLampCubes::GLLampCubes(GLCasterDepth& casters)
    : m_casters(casters)
    , m_sampler("lamp_cubes", GLShadowAtlas::comparing()) {
    // Depth alone: no color buffer is drawn or read.
    m_fbo.setDrawBuffer(GL_NONE);
    m_fbo.setReadBuffer(GL_NONE);
}

GLLampCubes::~GLLampCubes() = default;

void GLLampCubes::setLamps(
    const GLBakeFrame& frame,
    const std::vector<LightData>& lights,
    const Math::AABB& region
) {
    m_side = frame.view.settings->probeResolution;
    m_wanted.clear();
    for (size_t i = 0; i < std::min<size_t>(lights.size(), Config::MAX_LIGHTS); ++i) {
        if (castsLampCube(lights[i], region)) m_wanted.push_back({i});
    }
    // An array that is made anew keeps no cube.
    if (!isRoomy()) return;
    for (Wanted& wanted : m_wanted) {
        const auto kept = std::find(m_cubes.begin(), m_cubes.end(), lampOf(frame, lights[wanted.light]));
        if (kept != m_cubes.end()) wanted.cube = static_cast<int>(kept - m_cubes.begin());
    }
}

std::optional<GLLampCubes::Step> GLLampCubes::nextStep() const {
    if (!isRoomy()) return Step{true, bytes()};
    const auto isDrawn = [](const Wanted& wanted) { return wanted.cube != NONE; };
    if (std::all_of(m_wanted.begin(), m_wanted.end(), isDrawn)) return std::nullopt;
    return Step{};
}

uint64_t GLLampCubes::step(const GLBakeFrame& frame, const std::vector<LightData>& lights) {
    if (!isRoomy()) {
        make(frame.spent);
        return bytes();
    }
    const auto placeOf = [&](int cube) {
        return std::find_if(m_wanted.begin(), m_wanted.end(), [cube](const Wanted& w) { return w.cube == cube; });
    };
    const auto undrawn = placeOf(NONE);
    int spare = 0;
    while (placeOf(spare) != m_wanted.end()) ++spare;

    const LightData& light = lights[undrawn->light];
    draw(frame, light, spare);
    m_cubes[static_cast<size_t>(spare)] = lampOf(frame, light);
    undrawn->cube = spare;
    return 1;
}

void GLLampCubes::bind(std::vector<int>& slots) const {
    if (m_wanted.empty()) return;
    for (const Wanted& wanted : m_wanted) {
        VKM_ASSERT(wanted.cube != NONE, "the lamps' cubes are bound with a step left");
        slots[wanted.light] = wanted.cube;
    }
    m_depth->bindSlot(GLBindings::ShadowTextureSlots::CUBE);
    m_sampler.bindSlot(GLBindings::ShadowTextureSlots::CUBE);
}

void GLLampCubes::forget() {
    m_cubes.assign(m_cubes.size(), std::nullopt);
    for (Wanted& wanted : m_wanted) wanted.cube = NONE;
}

void GLLampCubes::release(GLSpentTextures& spent) {
    if (m_depth) spent.add(std::move(*m_depth));
    m_depth.reset();
    m_cubes.clear();
    forget();
}

GLLampCubes::Lamp GLLampCubes::lampOf(const GLBakeFrame& frame, const LightData& light) {
    return {light.position, shadowRange(light), frame.fixed.digest(lampBounds(light), GLFixedWorld::Reads::Cuts)};
}

bool GLLampCubes::isRoomy() const {
    return m_wanted.empty() || (m_depth && m_depth->width() == m_side && m_cubes.size() >= m_wanted.size());
}

uint64_t GLLampCubes::bytes() const {
    return m_wanted.size() * FACES * uint64_t{m_side} * m_side * TEXEL_BYTES;
}

void GLLampCubes::make(GLSpentTextures& spent) {
    release(spent);
    m_cubes.resize(m_wanted.size());
    const auto layers = static_cast<uint32_t>(m_cubes.size());
    m_depth = std::make_unique<Vkm::OpenGL::Texture>(
        "lamp_cubes",
        Vkm::OpenGL::TextureShape{GL_TEXTURE_CUBE_MAP_ARRAY, GL_DEPTH_COMPONENT24, m_side, m_side, layers, 1}
    );
}

void GLLampCubes::draw(const GLBakeFrame& frame, const LightData& light, int cube) {
    const RenderObjects& objects = *frame.view.objects;
    const Math::AABB bounds = lampBounds(light);
    m_inReach.clear();
    for (uint32_t i = 0; i < objects.fixedCasterCount; ++i) {
        const uint32_t o = objects.scene[i];
        if (frame.fixed.boxOf(o).meets(bounds)) m_inReach.push_back(o);
    }

    const glm::mat4 projection = glm::perspective(glm::radians(90.0f), 1.0f, SHADOW_NEAR, shadowRange(light));
    m_fbo.bind();
    for (uint32_t face = 0; face < FACES; ++face) {
        const glm::mat4 lightVP     = projection * Vkm::OpenGL::cubeFaceView(face, light.position);
        const Math::Frustum frustum = Math::extractFrustum(lightVP);
        m_inFace.clear();
        for (const uint32_t o : m_inReach) {
            if (Math::frustumIntersectsAABB(frustum, frame.fixed.boxOf(o))) m_inFace.push_back(o);
        }
        m_fbo.attachLayer(GL_DEPTH_ATTACHMENT, *m_depth, 0, static_cast<uint32_t>(cube) * FACES + face);
        m_fbo.clearDepth(GLDepth::SHADOW_CLEAR);
        m_casters.draw(frame, m_inFace, GLDepth::shadowProjection(lightVP), m_depth->width());
    }
}

} // namespace Vkm::Engine

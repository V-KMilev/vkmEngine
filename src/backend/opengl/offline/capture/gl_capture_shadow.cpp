#include "offline/capture/gl_capture_shadow.h"

#include <algorithm>
#include <limits>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "storage/light/gl_shadow_atlas.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_capture_lighting.h"
#include "offline/gl_fixed_world.h"
#include "offline/gl_shaded_region.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLCaptureShadow::GLCaptureShadow(GLCasterDepth& casters)
    : m_casters(casters)
    , m_lamps(casters)
    , m_sampler("capture_shadow", GLShadowAtlas::comparing()) {
    // Depth alone: no color buffer is drawn or read.
    m_fbo.setDrawBuffer(GL_NONE);
    m_fbo.setReadBuffer(GL_NONE);
}

GLCaptureShadow::~GLCaptureShadow() = default;

void GLCaptureShadow::setLights(const GLBakeFrame& frame, const Math::AABB& box) {
    m_taken = frame.view.lists.lights;
    m_box   = box;
    m_lamps.setLamps(frame, m_taken, captureRegion(box));
}

void GLCaptureShadow::bind(const GLBakeFrame& frame) {
    SunKey key;
    key.box   = m_box;
    key.sun   = shadingSun(m_taken);
    key.shade = frame.fixed.shadeDigest(m_box, key.sun);
    if (!(m_sun.key == key)) drawSun(frame, key);

    const auto lightCount = static_cast<uint32_t>(std::min<size_t>(m_taken.size(), Config::MAX_LIGHTS));
    m_slots.assign(lightCount, -1);
    const LightData* sun = lowestSlotDirectionalCaster(m_taken);
    if (sun && m_sun.casts) {
        const auto index = static_cast<size_t>(sun - m_taken.data());
        if (index < lightCount) m_slots[index] = 0;
    }
    m_lamps.bind(m_slots);
    if (!m_lights) m_lights.emplace();
    const bool forCapture = true;
    m_lights->update(m_taken, {m_slots.data(), lightCount}, forCapture);
    if (!m_sun.casts) return;

    m_sun.block.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::SHADOW);
    m_sun.map->bindSlot(GLBindings::ShadowTextureSlots::ATLAS_2D);
    m_sampler.bindSlot(GLBindings::ShadowTextureSlots::ATLAS_2D);
}

void GLCaptureShadow::forget() {
    m_sun.key.reset();
    m_lamps.forget();
}

void GLCaptureShadow::release(GLSpentTextures& spent) {
    if (m_sun.map) spent.add(std::move(*m_sun.map));
    m_sun = SunMap{};
    m_lamps.release(spent);
    m_lights.reset();
}

void GLCaptureShadow::drawSun(const GLBakeFrame& frame, const SunKey& key) {
    m_sun.key   = key;
    m_sun.casts = false;
    if (key.sun == glm::vec3(0.0f)) return;

    constexpr uint32_t SIDE = ShadedRegion::MAP_SIDE;
    const RenderObjects& objects = *frame.view.objects;
    const ShadedRegion shaded = ShadedRegion::of(key.box, key.sun);
    const glm::vec3 lo = shaded.receivers.min;
    glm::vec3 hi = shaded.receivers.max;
    // A box of no size has no footprint to draw a map over.
    if (shaded.margin <= 0.0f) return;
    // By the boxes the key's shade digest is made of.
    m_overBox.clear();
    for (uint32_t i = 0; i < objects.fixedCasterCount; ++i) {
        const uint32_t o = objects.scene[i];
        const Math::AABB caster = shaded.seen(frame.fixed.boxOf(o));
        if (!shaded.isShadedBy(caster)) continue;
        hi.z = std::max(hi.z, caster.max.z + shaded.margin);
        m_overBox.push_back(o);
    }
    m_sun.casts = !m_overBox.empty();
    if (!m_sun.casts) return;

    // The view looks down -z, so what lies nearest the light has the largest z.
    const glm::mat4 lightVP = glm::ortho(lo.x, hi.x, lo.y, hi.y, -hi.z, -lo.z) * shaded.toLight;

    if (!m_sun.map) m_sun.map = GLShadowAtlas::depthMap("capture_shadow", SIDE, SIDE);

    // Casters at the level of detail they were given, as the capture draws them.
    m_fbo.bind();
    m_fbo.attach(GL_DEPTH_ATTACHMENT, *m_sun.map);
    m_fbo.clearDepth(GLDepth::SHADOW_CLEAR);
    m_casters.draw(frame, m_overBox, GLDepth::shadowProjection(lightVP), SIDE);

    // One "cascade" covering everything: the whole map, read as the tile of what moves, with a reach no distance passes and no sun layer.
    ShadowUBOData data{};
    data.csmBase       = 0;
    data.csmCount      = 1;
    data.moverCount    = 1;
    data.cascadeSplits = glm::vec4(std::numeric_limits<float>::max());

    const float width      = std::max(hi.x - lo.x, hi.y - lo.y);
    const float worldTexel = width / static_cast<float>(SIDE);
    data.s2d[0] = Shadow2DGPU::orthographic(lightVP, worldTexel, width, hi.z - lo.z, 0.0f);  // hard kernel
    m_sun.block.send(data);
}

} // namespace Vkm::Engine

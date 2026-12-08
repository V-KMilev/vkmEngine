#include "offline/capture/gl_capture_shadow.h"

#include <algorithm>
#include <limits>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/sampler.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "frame/light/gl_lights.h"
#include "storage/light/gl_shadow_atlas.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_capture_lighting.h"
#include "offline/gl_fixed_world.h"
#include "offline/gl_shaded_region.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLCaptureShadow::GLCaptureShadow(GLCasterDepth& casters) : m_casters(casters) {
    // Depth alone: no color buffer is drawn or read.
    m_fbo.setDrawBuffer(GL_NONE);
    m_fbo.setReadBuffer(GL_NONE);
}

GLCaptureShadow::~GLCaptureShadow() = default;

void GLCaptureShadow::forget() {
    for (ShadowSlot& slot : m_slots) slot.key.reset();
}

void GLCaptureShadow::release(GLSpentTextures& spent) {
    for (ShadowSlot& slot : m_slots) {
        if (slot.map) spent.add(std::move(*slot.map));
        slot = ShadowSlot{};
    }
}

void GLCaptureShadow::bind(const GLBakeFrame& frame, const Math::AABB& region, GLLights& lights) {
    ShadowKey key;
    key.region = region;
    key.sun    = shadingSun(frame.view.lists.lights);
    key.shade  = frame.fixed.shadeDigest(region, key.sun);

    const int slot     = slotFor(key);
    ShadowSlot& shadow = m_slots[slot];
    if (!shadow.key || !(*shadow.key == key)) {
        shadow.key = key;
        draw(frame, key, shadow);
    }
    use(slot, frame.view, lights);
}

void GLCaptureShadow::use(int slot, const RenderView& view, GLLights& lights) {
    ShadowSlot& shadow = m_slots[slot];
    shadow.used = ++m_clock;

    // The lights, the shadowed sun on the map's slot while it casts.
    const size_t lightCount = std::min<size_t>(view.lists.lights.size(), Config::MAX_LIGHTS);
    m_lightSlots.assign(lightCount, -1);
    const LightData* sun = lowestSlotDirectionalCaster(view.lists.lights);
    if (sun && shadow.casts) {
        const auto index = static_cast<size_t>(sun - view.lists.lights.data());
        if (index < lightCount) m_lightSlots[index] = 0;
    }
    const bool steady = true;
    lights.update(view.lists.lights, {m_lightSlots.data(), static_cast<uint32_t>(lightCount)}, steady);
    if (!shadow.casts) return;

    shadow.block.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::SHADOW);
    shadow.map->bindSlot(GLBindings::ShadowTextureSlots::ATLAS_2D);
    m_sampler->bindSlot(GLBindings::ShadowTextureSlots::ATLAS_2D);
}

int GLCaptureShadow::slotFor(const ShadowKey& key) const {
    int slot = 0;
    for (int i = 0; i < SHADOW_SLOTS; ++i) {
        if (m_slots[i].key && *m_slots[i].key == key) return i;
        if (m_slots[i].used < m_slots[slot].used) slot = i;
    }
    return slot;
}

void GLCaptureShadow::draw(const GLBakeFrame& frame, const ShadowKey& key, ShadowSlot& shadow) {
    shadow.casts = false;
    if (key.sun == glm::vec3(0.0f)) return;

    constexpr uint32_t SIDE = ShadedRegion::MAP_SIDE;
    const RenderObjects& objects = *frame.view.objects;
    const ShadedRegion shaded = ShadedRegion::of(key.region, key.sun);
    const glm::vec3 lo = shaded.receivers.min;
    glm::vec3 hi = shaded.receivers.max;
    // A box of no size has no footprint to draw a map over.
    if (shaded.margin <= 0.0f) return;
    // Fixed casters by the boxes the key's shade digest is made of.
    m_overRegion.clear();
    for (uint32_t i = 0; i < objects.casterCount; ++i) {
        const uint32_t o = objects.scene[i];
        const bool fixed = i < objects.fixedCasterCount;
        const Math::AABB caster = shaded.seen(fixed ? frame.fixed.boxOf(o) : objects.bounds[o]);
        if (!shaded.isShadedBy(caster)) continue;
        hi.z = std::max(hi.z, caster.max.z + shaded.margin);
        m_overRegion.push_back(o);
    }
    shadow.casts = !m_overRegion.empty();
    if (!shadow.casts) return;

    // The view looks down -z, so what lies nearest the light has the largest z.
    const glm::mat4 lightVP = glm::ortho(lo.x, hi.x, lo.y, hi.y, -hi.z, -lo.z) * shaded.toLight;

    if (!shadow.map) shadow.map = GLShadowAtlas::depthMap("capture_shadow", SIDE, SIDE);
    if (!m_sampler) m_sampler = std::make_unique<Vkm::OpenGL::Sampler>(
        "capture_shadow",
        GLShadowAtlas::comparing()
    );

    // Casters in their bind pose and at the level of detail they were given, as the capture draws them.
    m_fbo.bind();
    m_fbo.attach(GL_DEPTH_ATTACHMENT, *shadow.map);
    m_fbo.clearDepth(GLDepth::SHADOW_CLEAR);
    m_casters.draw(frame, m_overRegion, GLDepth::shadowProjection(lightVP), SIDE, MeshOf::Base);

    // One "cascade" covering everything: the whole map, read as the tile of what moves, with a reach no distance passes and no sun layer.
    ShadowUBOData data{};
    data.csmBase       = 0;
    data.csmCount      = 1;
    data.moverCount    = 1;
    data.cascadeSplits = glm::vec4(std::numeric_limits<float>::max());

    const float width      = std::max(hi.x - lo.x, hi.y - lo.y);
    const float worldTexel = width / static_cast<float>(SIDE);
    data.s2d[0] = Shadow2DGPU::orthographic(lightVP, worldTexel, width, hi.z - lo.z, 0.0f);  // hard kernel
    shadow.block.send(data);
}

} // namespace Vkm::Engine

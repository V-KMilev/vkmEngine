#include "offline/gl_capture_lighting.h"

#include <algorithm>

#include "base/fnv1a.h"
#include "base/reflect/field_count.h"
#include "convention/gl_sun_step.h"
#include "frame/light/gl_shadow_shape.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_fixed_world.h"
#include "offline/gl_shaded_region.h"
#include "system/render/data/light_data.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

bool canLight(const LightData& light, const Math::AABB& region) {
    return light.type == LightType::Directional || region.distanceTo(light.position) <= light.radius;
}

uint64_t shadeDigest(const GLBakeFrame& frame, const Math::AABB& box) {
    const std::vector<LightData>& lights = frame.view.lists.lights;
    const Math::AABB region = captureRegion(box);
    uint64_t digest = frame.fixed.shadeDigest(box, shadingSun(lights));
    for (const LightData& light : lights) {
        if (castsLampCube(light, region)) digest += frame.fixed.digest(lampBounds(light), GLFixedWorld::Reads::Cuts);
    }
    return digest;
}

} // namespace

// Counted, as a size would miss one in a padding hole.
static_assert(
    Reflect::FIELD_COUNT<LightData> == 16,
    "a field added to LightData goes in lightingDigest, or says why not"
);

uint64_t lightingDigest(const std::vector<LightData>& lights, const Math::AABB& region) {
    uint64_t digest = FNV1A_OFFSET_BASIS;
    const auto mix  = [&digest](const auto& field) { digest = fnv1a64Bytes(&field, sizeof(field), digest); };
    for (const LightData& light : lights) {
        if (!light.inCaptures || !canLight(light, region)) continue;
        const bool casts = light.shadows != LightShadows::None;
        mix(light.type);
        mix(light.color);
        mix(light.intensity * light.captureShare);
        mix(light.sourceRadius);
        switch (light.type) {
            case LightType::Directional:
                mix(light.entitySlot);
                mix(sunStep(light.direction));
                mix(light.shadows);
                break;
            case LightType::Point:
                mix(light.position);
                mix(light.radius);
                mix(casts);
                break;
            case LightType::Spot:
                mix(light.position);
                mix(light.radius);
                mix(casts);
                mix(light.direction);
                mix(light.innerConeAngle);
                mix(light.outerConeAngle);
                break;
            case LightType::Count:
                break;
        }
    }
    return digest;
}

glm::vec3 shadingSun(const std::vector<LightData>& lights) {
    const LightData* sun = lowestSlotDirectionalCaster(lights);
    return sun && sun->inCaptures ? sunStep(sun->direction) : glm::vec3(0.0f);
}

bool castsLampCube(const LightData& light, const Math::AABB& region) {
    return light.type != LightType::Directional && light.shadows != LightShadows::None
        && light.inCaptures && canLight(light, region);
}

Math::AABB lampBounds(const LightData& light) {
    const float range = shadowRange(light);
    return {light.position - range, light.position + range};
}

bool isShadeUp(const GLBakeFrame& frame, const Math::AABB& box) {
    const std::vector<LightData>& lights = frame.view.lists.lights;
    const Math::AABB region = captureRegion(box);
    return frame.fixed.isShadeUp(box, shadingSun(lights))
        && std::all_of(lights.begin(), lights.end(), [&](const LightData& light) {
            return !castsLampCube(light, region) || frame.fixed.isUp(lampBounds(light));
        });
}

CaptureLighting lightOver(const GLBakeFrame& frame, const CaptureAmbient& ambient, const Math::AABB& box) {
    const std::vector<LightData>& lights = frame.view.lists.lights;
    CaptureLighting light;
    light.lights  = lightingDigest(lights, captureRegion(box));
    light.shade   = shadeDigest(frame, box);
    light.ambient = ambient;
    return light;
}

void FollowedLight::follow(const GLBakeFrame& frame, const CaptureAmbient& ambient, const Math::AABB& box) {
    const std::vector<LightData>& lights = frame.view.lists.lights;
    m_now.lights  = lightingDigest(lights, captureRegion(box));
    m_now.shade   = m_litBy.shade;
    m_now.ambient = ambient;
    // A rest is watched whole, from the frame the light is current again.
    if (!isCurrent()) {
        m_shade = {};
        return;
    }
    m_shade.see(shadeDigest(frame, box), frame.view.frameSeconds);
    if (frame.covered || m_shade.settled()) m_now.shade = m_shade.last();
}

} // namespace Vkm::Engine

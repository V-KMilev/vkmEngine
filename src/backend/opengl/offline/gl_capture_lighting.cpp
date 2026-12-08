#include "offline/gl_capture_lighting.h"

#include "base/fnv1a.h"
#include "base/reflect/field_count.h"
#include "convention/gl_sun_step.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_fixed_world.h"
#include "offline/gl_shaded_region.h"
#include "system/render/data/light_data.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

bool canLight(const LightData& light, const Math::AABB& region) {
    if (light.type == LightType::Directional) return true;
    const glm::vec3 nearest = glm::clamp(light.position, region.min, region.max);
    const glm::vec3 apart   = nearest - light.position;
    return glm::dot(apart, apart) <= light.radius * light.radius;
}

} // namespace

// Counted, as a size would miss one in a padding hole.
static_assert(
    Reflect::FIELD_COUNT<LightData> == 15,
    "a field added to LightData goes in lightingDigest, or says why not"
);

uint64_t lightingDigest(const std::vector<LightData>& lights, const Math::AABB& region) {
    uint64_t digest = FNV1A_OFFSET_BASIS;
    const auto mix  = [&digest](const auto& field) { digest = fnv1a64Bytes(&field, sizeof(field), digest); };
    for (const LightData& light : lights) {
        if (!light.inCaptures || !canLight(light, region)) continue;
        mix(light.type);
        mix(light.color);
        mix(light.intensity);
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
                break;
            case LightType::Spot:
                mix(light.position);
                mix(light.radius);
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

CaptureLighting lightOver(
    const GLBakeFrame& frame,
    const CaptureLighting& everywhere,
    const Math::AABB& box
) {
    const std::vector<LightData>& lights = frame.view.lists.lights;
    CaptureLighting light = everywhere;
    light.lights = lightingDigest(lights, captureRegion(box));
    light.shade  = frame.fixed.shadeDigest(box, shadingSun(lights));
    return light;
}

void FollowedLight::follow(
    const GLBakeFrame& frame,
    const CaptureLighting& everywhere,
    const Math::AABB& box
) {
    const std::vector<LightData>& lights = frame.view.lists.lights;
    m_now        = everywhere;
    m_now.lights = lightingDigest(lights, captureRegion(box));
    m_now.shade  = m_litBy.shade;
    // A rest is watched whole, from the frame the light is current again.
    if (!isCurrent()) {
        m_shade = {};
        return;
    }
    m_shade.see(frame.fixed.shadeDigest(box, shadingSun(lights)), frame.view.frameSeconds);
    if (frame.covered || m_shade.settled()) m_now.shade = m_shade.last();
}

} // namespace Vkm::Engine

#include "ecs/component/light/light.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include <glm/gtc/constants.hpp>

#include "ecs/scene.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/settings/sky_settings.h"

namespace Vkm::Engine {

namespace {

constexpr double FLICKER_RATE = 6.0;  ///< In cycles a second, for the slowest of the sines.

constexpr double FLICKER_NOTES[] = {1.0, 2.31, 4.17};  ///< The rates of the sines, as multiples of the slowest.

constexpr double SLOT_LEAD = 0.618034;  ///< How many seconds a light is ahead of the one a slot below, so that neighbors differ.

constexpr float BULB_RADIUS = 0.03f;  ///< In meters: a household bulb.

constexpr float SPOT_REACH = 20.0f;  ///< In meters.

} // namespace

float flickerWave(const Light& light, double seconds, uint32_t slot) {
    const float depth = std::clamp(light.flicker, 0.0f, 1.0f);
    if (depth <= 0.0f || light.type == LightType::Directional) return 1.0f;
    const double now = seconds + SLOT_LEAD * static_cast<double>(slot);
    double wave = 0.0;
    for (const double note : FLICKER_NOTES) {
        const double cycles = now * FLICKER_RATE * note;
        wave += std::sin(glm::two_pi<double>() * (cycles - std::floor(cycles)));
    }
    const double dim = 0.5 + 0.5 * wave / static_cast<double>(std::size(FLICKER_NOTES));
    return 1.0f - depth * static_cast<float>(dim);
}

EntityId findKeyLight(const Scene& scene) {
    return findLowestSlot<Light, Transform>(scene, [&](EntityId id, const Light& light, const Transform&) {
        return light.type == LightType::Directional && !isHidden(scene, id);
    });
}

Light generateLight(LightType type) {
    Light light;
    light.type = type;
    if (type == LightType::Directional) return light;

    // Light falls off with the square of the distance.
    light.intensity    = SkySettings{}.lightIntensity * Light::LAMP_HEIGHT * Light::LAMP_HEIGHT;
    light.sourceRadius = BULB_RADIUS;
    if (type == LightType::Spot) light.radius = SPOT_REACH;
    return light;
}

} // namespace Vkm::Engine

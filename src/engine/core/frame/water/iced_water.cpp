#include "core/frame/water/iced_water.h"

#include <algorithm>

#include "core/frame/weather/weather_data.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

IcedWater IcedWater::of(const Water& water, float ice) {
    IcedWater iced{water};
    const float still = 1.0f - water.waves;
    if (still <= 0.0f) return iced;
    iced.frozen = std::clamp((ice - water.waves) / still, 0.0f, 1.0f);
    const float open = std::max(1.0f - iced.frozen / CLOSED, 0.0f);
    iced.moves.waves     *= open;
    iced.moves.ripples   *= open;
    iced.moves.flow      *= open;
    iced.moves.foam      *= open;
    iced.moves.waterline *= open;
    return iced;
}

bool collidesNow(const Scene& scene, EntityId entity, const Collider* collider) {
    if (!collider || !collider->enabled) return false;
    const Water* water = collider->isTrigger ? nullptr : scene.tryGet<Water>(entity);
    if (!water) return true;
    const Rigidbody* body = scene.tryGet<Rigidbody>(entity);
    if (body && body->motion == Physics::Motion::Dynamic) return true;
    const WeatherData* weather = scene.findState<WeatherData>();
    return weather && IcedWater::of(*water, weather->ground.ice).frozen >= IcedWater::CLOSED;
}

} // namespace Vkm::Engine

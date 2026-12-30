// What a game can ask about the weather at a place through the behavior API.

#include <glm/glm.hpp>

#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "system/script/behavior_api.h"
#include "system/weather/weather_sample.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"

namespace WeatherAsked {

namespace Engine = Vkm::Engine;

class Camper : public Engine::Behavior<Camper> {
    public:
        void onFixedUpdate(float) override { weather = weatherAt(worldPosition()); }

    public:
        Engine::WeatherSample weather;
};

} // namespace WeatherAsked

VKM_BEHAVIOR(::WeatherAsked::Camper)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using WeatherAsked::Camper;

namespace {

Camper& addCamper(Scene& scene, const glm::vec3& at) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    scene.add(id, pose);
    return addBehavior<Camper>(scene, id);
}

} // namespace

TEST("a behavior asks the weather at a place: a roof keeps off what falls and what lies, a gale brings the rain in under its edge, and a wall keeps it off the ground behind") {
    constexpr float ROOF_REACHES = 4.0f;  // From its middle, in meters.
    constexpr float WALL = 10.0f;         // Where it stands along X, the way that the gale blows.
    struct Seen { WeatherSample open, middle, edge, behind, crate; };
    const auto seenIn = [&](float wind) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        addBody(scene, {0.0f, 3.1f, 0.0f}, box({ROOF_REACHES, 0.1f, ROOF_REACHES}), Vkm::Physics::Motion::Static);
        addBody(scene, {WALL, 2.0f, 0.0f}, box({0.1f, 2.0f, 4.0f}), Vkm::Physics::Motion::Static);
        const EntityId crate = addBody(scene, {-15.0f, 0.5f, 0.0f}, box(glm::vec3(0.5f)), Vkm::Physics::Motion::Static);

        WeatherSettings& weather = scene.environment().weather;
        weather.rain          = 0.8f;
        weather.windSpeed     = wind;
        weather.windDirection = 90.0f;
        weather.gusts         = 0.0f;

        // Feet stand a little in the ground.
        constexpr float FEET = -0.02f;
        Camper& open   = addCamper(scene, {-10.0f, FEET, 0.0f});
        Camper& middle = addCamper(scene, {0.0f, FEET, 0.0f});
        Camper& edge   = addCamper(scene, {0.5f - ROOF_REACHES, FEET, 0.0f});
        Camper& behind = addCamper(scene, {WALL + 1.0f, FEET, 0.0f});
        Camper& inside = addBehavior<Camper>(scene, crate);
        game.run(2);
        return Seen{open.weather, middle.weather, edge.weather, behind.weather, inside.weather};
    };

    const Seen calm = seenIn(0.0f);
    CHECK(calm.open.rain == 0.8f);
    CHECK(calm.open.ground.wet > 0.5f);
    CHECK(calm.open.wind == glm::vec2(0.0f));
    CHECK(calm.middle.rain == 0.0f);
    CHECK(calm.middle.ground.wet == 0.0f);
    CHECK(calm.edge.rain == 0.0f);
    CHECK(calm.behind.rain == 0.8f);
    CHECK(calm.crate.rain == 0.8f);

    const Seen gale = seenIn(30.0f);
    CHECK_NEAR(gale.open.wind.x, 30.0f, 0.01f);
    CHECK(gale.middle.rain == 0.0f);
    CHECK(gale.edge.rain == 0.8f);
    CHECK(gale.behind.rain == 0.0f);
    CHECK(gale.behind.ground.wet > 0.5f);
}

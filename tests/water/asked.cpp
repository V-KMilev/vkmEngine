// What a game can ask about the water through the behavior API.

#include <cmath>
#include <vector>

#include "core/frame/water/water_data.h"
#include "engine_defaults.h"
#include "system/script/behavior_api.h"

#include "harness/check.h"
#include "harness/world.h"

namespace WaterAsked {

namespace Engine = Vkm::Engine;

class Wader : public Engine::Behavior<Wader> {
    public:
        void onFixedUpdate(float) override { water = waterAt(worldPosition()); }

    public:
        Engine::WaterSample water;
};

} // namespace WaterAsked

VKM_BEHAVIOR(::WaterAsked::Wader)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using WaterAsked::Wader;

namespace {

Wader& addWader(Scene& scene, const glm::vec3& at) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    scene.add(id, pose);
    return addBehavior<Wader>(scene, id);
}

} // namespace

TEST("a behavior asks the water at a point: under the sea it is wet and as deep as the surface over it, above it dry, and off its edge there is none") {
    Game game;
    Scene& scene = game.scene();
    const EntityId sea = scene.createEntity();
    Transform sheet;
    sheet.scale = {200.0f, 1.0f, 200.0f};
    scene.add(sea, sheet);
    Mesh mesh;
    mesh.mesh = game.resources().add(engineShape(EngineDefaults::Shapes::PLANE), "test:sea");
    scene.add(sea, mesh);
    Water open;
    open.waves = 1.0f;
    open.depth = 0.0f;
    scene.add(sea, open);
    scene.environment().waves.shape.windSpeed = 10.0f;
    const glm::vec3 deep(10.0f, -6.0f, 10.0f);
    Wader& under = addWader(scene, deep);
    Wader& above = addWader(scene, {10.0f, 6.0f, 10.0f});
    Wader& off   = addWader(scene, {500.0f, -6.0f, 500.0f});

    game.run(3);

    // The surface stands no farther from the sea's rest height, 0, than the waves can carry it.
    const float most = scene.state<WaterData>().waves().surface.maxDisplacement().y;
    CHECK(under.water.found);
    CHECK(under.water.wet);
    CHECK(under.water.body == sea);
    CHECK(std::abs(under.water.surface) <= most);
    CHECK(above.water.found);
    CHECK(!above.water.wet);
    CHECK(!off.water.found);
}

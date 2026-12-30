// What touches what, as the engine reports it.

#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "base/event/event_bus.h"
#include "ecs/scene.h"
#include "io/project/tick_rate.h"
#include "system/physics/physics_events.h"
#include "system/physics/physics_system.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

struct Seen {
    std::vector<CollisionEvent> collisions;
    std::vector<TriggerEvent>   triggers;
};

void listen(Game& game, Seen& seen) {
    game.events().subscribe<CollisionEvent>(
        [&seen](const CollisionEvent& e) { seen.collisions.push_back(e); }
    );
    game.events().subscribe<TriggerEvent>([&seen](const TriggerEvent& e) { seen.triggers.push_back(e); });
}

int count(const Seen& seen, EntityId trigger, EntityId other, ContactPhase phase) {
    int n = 0;
    for (const TriggerEvent& e : seen.triggers) n += e.trigger == trigger && e.other == other && e.phase == phase;
    return n;
}

} // namespace

TEST("a trigger reports what enters, stays and leaves, pushes nothing, and never senses the floor") {
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addFloor(scene);
    // A static zone that stands on the floor, and a crate that falls through it.
    const EntityId zone = addBody(
        scene,
        {0.0f, 1.0f, 0.0f},
        box({2.0f, 1.0f, 2.0f}),
        Physics::Motion::Static
    );
    scene.get<Collider>(zone).isTrigger = true;
    const EntityId crate = addCrate(scene, {0.0f, 5.0f, 0.0f});
    Seen seen;
    listen(game, seen);

    game.run(120);
    CHECK_NEAR(positionOf(scene, crate).y, 0.5f, 0.01f);
    CHECK(count(seen, zone, crate, ContactPhase::Began) == 1);
    CHECK(count(seen, zone, crate, ContactPhase::Stayed) > 0);
    CHECK(count(seen, zone, floor, ContactPhase::Began) == 0);
    for (const CollisionEvent& e : seen.collisions) CHECK((e.a != zone && e.b != zone));
}

TEST("contacts begin, stay and end in slot order, each pair named the same way every tick") {
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addFloor(scene);
    std::vector<EntityId> crates;
    for (int i = 0; i < 4; ++i) crates.push_back(addCrate(scene, {i * 2.0f - 3.0f, 0.5f, 0.0f}));
    Seen seen;
    listen(game, seen);

    game.run(20, [&](int frame) {
        if (frame == 10) scene.destroyEntity(crates[1]);
    });

    std::vector<CollisionEvent> began, ended;
    for (const CollisionEvent& e : seen.collisions) {
        CHECK(e.a.slot() < e.b.slot());
        if (e.phase == ContactPhase::Began) began.push_back(e);
        if (e.phase == ContactPhase::Ended) ended.push_back(e);
    }
    REQUIRE(began.size() == 4);
    for (size_t i = 0; i < began.size(); ++i) {
        CHECK(began[i].a == floor);
        CHECK(began[i].b == crates[i]);
        CHECK_NEAR(began[i].normal, glm::vec3(0.0f, 1.0f, 0.0f), 1e-3f);
    }
    REQUIRE(ended.size() == 1);
    CHECK(ended[0].b == crates[1]);
}

TEST("a landing and a shot through a loose crate are heard as hard as they struck, from either body's side, and a pass through a trigger once, however long the tick") {
    for (const uint32_t tickRate : {60u, 30u, Config::MIN_TICK_RATE}) {
        Game game(tickRate);
        Scene& scene = game.scene();
        const EntityId floor = addFloor(scene);
        const EntityId crate = addCrate(scene, {0.0f, 5.5f, 0.0f});
        // A crate that enters at 0.05 s and leaves at 0.2 s, within one tick at the lowest rate.
        const EntityId zone = addBody(
            scene,
            {0.0f, 4.0f, 10.0f},
            box({0.1f, 2.0f, 2.0f}),
            Physics::Motion::Static
        );
        scene.get<Collider>(zone).isTrigger = true;
        const EntityId dart = addCrate(scene, {-1.0f, 4.0f, 10.0f});
        bodyOf(scene, dart).gravityScale   = 0.0f;
        bodyOf(scene, dart).linearVelocity = {8.0f, 0.0f, 0.0f};
        // A ball that flies through a crate within the first step of the physics.
        const EntityId target = addCrate(scene, {1.2f, 4.0f, -10.0f});
        const EntityId bullet = addBody(scene, {0.0f, 4.0f, -10.0f}, capsule(0.05f, 0.0f));
        bodyOf(scene, target).gravityScale   = 0.0f;
        bodyOf(scene, bullet).gravityScale   = 0.0f;
        bodyOf(scene, bullet).linearVelocity = {150.0f, 0.0f, 0.0f};
        Seen seen;
        listen(game, seen);

        game.run(static_cast<int>(tickRate * 3 / 2));

        CHECK(count(seen, zone, dart, ContactPhase::Began) == 1);
        CHECK(count(seen, zone, dart, ContactPhase::Ended) == 1);
        REQUIRE(seen.collisions.size() > 2);
        const Collision hit = Collision::seenBy(seen.collisions[0], bullet);
        CHECK(hit.other == target);
        CHECK_NEAR(hit.point, glm::vec3(0.7f, 4.0f, -10.0f), 0.01f);
        CHECK_NEAR(hit.normal, glm::vec3(-1.0f, 0.0f, 0.0f), 1e-3f);
        CHECK_NEAR(hit.speed, 150.0f, 0.1f);
        CHECK(seen.collisions[1].phase == ContactPhase::Ended);
        const CollisionEvent& landing = seen.collisions[2];
        // sqrt(2 g h) = 9.9 m/s after a 5 m drop.
        CHECK_NEAR(landing.speed, 9.9f, 0.3f);
        CHECK_NEAR(Collision::seenBy(landing, crate).normal, glm::vec3(0.0f, 1.0f, 0.0f), 1e-3f);
        CHECK_NEAR(Collision::seenBy(landing, floor).normal, glm::vec3(0.0f, -1.0f, 0.0f), 1e-3f);
        CHECK(Collision::seenBy(landing, floor).other == crate);
    }
}

TEST("a resting pile allocates nothing a tick") {
#if defined(_WIN32)
    skip("the engine's own operator new calls, in its DLL, are not counted on Windows");
#endif
    World frame;
    Scene& scene = frame.scene;
    addFloor(scene);
    for (int i = 0; i < 20; ++i) {
        const EntityId crate = addCrate(scene, {(i % 5) * 1.1f, 0.5f + (i / 5), 0.0f});
        bodyOf(scene, crate).canSleep = false;
    }
    PhysicsSystem physics;
    frame.tick(physics, 120);

    const uint64_t before = allocations();
    frame.tick(physics, 100);
    CHECK(allocations() - before == 0);
}

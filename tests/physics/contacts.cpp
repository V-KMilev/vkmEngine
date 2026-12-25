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

TEST("a trigger senses a body leaving it and one destroyed inside it") {
    Game game;
    Scene& scene = game.scene();
    const EntityId zone = addBody(scene, {0.0f, 0.0f, 0.0f}, box(glm::vec3(1.0f)), Physics::Motion::Static);
    scene.get<Collider>(zone).isTrigger = true;
    const EntityId passing = addBody(scene, {-3.0f, 0.0f, 0.0f}, capsule(0.25f, 0.0f));
    const EntityId doomed  = addBody(scene, {0.0f, 0.0f, 0.6f}, capsule(0.25f, 0.0f));
    for (const EntityId id : {passing, doomed}) {
        bodyOf(scene, id).gravityScale  = 0.0f;
        bodyOf(scene, id).linearDamping = 0.0f;
        bodyOf(scene, id).canSleep      = false;
    }
    bodyOf(scene, passing).linearVelocity = {6.0f, 0.0f, 0.0f};
    Seen seen;
    listen(game, seen);

    game.run(90, [&](int frame) {
        if (frame == 30) scene.destroyEntity(doomed);
    });

    CHECK(count(seen, zone, passing, ContactPhase::Began) == 1);
    CHECK(count(seen, zone, passing, ContactPhase::Ended) == 1);
    CHECK(count(seen, zone, doomed, ContactPhase::Began) == 1);
    CHECK(count(seen, zone, doomed, ContactPhase::Ended) == 1);
    CHECK(positionOf(scene, passing).x > 5.0f);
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

TEST("a landing is heard with how hard it struck, and each body hears it from its own side") {
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addFloor(scene);
    const EntityId crate = addCrate(scene, {0.0f, 5.5f, 0.0f});
    Seen seen;
    listen(game, seen);

    game.run(90);

    REQUIRE(!seen.collisions.empty());
    const CollisionEvent& landing = seen.collisions.front();
    // sqrt(2 g h) = 9.9 m/s after a 5 m drop.
    CHECK_NEAR(landing.speed, 9.9f, 0.3f);
    CHECK_NEAR(Collision::seenBy(landing, crate).normal, glm::vec3(0.0f, 1.0f, 0.0f), 1e-3f);
    CHECK_NEAR(Collision::seenBy(landing, floor).normal, glm::vec3(0.0f, -1.0f, 0.0f), 1e-3f);
    CHECK(Collision::seenBy(landing, floor).other == crate);
}

TEST("a tick of several steps hears what touched in any of them, each pair once, as hard as it struck") {
    for (const uint32_t tickRate : {30u, Config::MIN_TICK_RATE}) {
        Game game(tickRate);
        Scene& scene = game.scene();
        addFloor(scene);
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
        Seen seen;
        listen(game, seen);

        game.run(static_cast<int>(tickRate * 3 / 2));

        CHECK(count(seen, zone, dart, ContactPhase::Began) == 1);
        CHECK(count(seen, zone, dart, ContactPhase::Ended) == 1);
        REQUIRE(!seen.collisions.empty());
        const CollisionEvent& landing = seen.collisions.front();
        CHECK(landing.b == crate);
        CHECK_NEAR(landing.speed, 9.9f, 0.3f);  // sqrt(2 g h) from 5 m, as with one step a tick.
    }
}

TEST("a tick of several steps tells of a touch by the step in which the two struck hardest") {
    Game game(30);
    Scene& scene = game.scene();
    addFloor(scene);
    // A board that swings down about one end on the floor. In the tick's first step only that end touches, at rest, and in the second the other end strikes at 3 m/s.
    const float tilt = 0.015f;
    const glm::vec3 half(1.0f, 0.1f, 0.2f);
    const glm::quat turned = glm::angleAxis(tilt, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec3 arm    = turned * glm::vec3(half.x, half.y, 0.0f);
    const EntityId board   = addBody(scene, {0.0f, arm.y - 0.0005f, 0.0f}, box(half), Physics::Motion::Dynamic, turned);
    const glm::vec3 spin(0.0f, 0.0f, -1.5f);
    bodyOf(scene, board).angularVelocity = spin;
    bodyOf(scene, board).linearVelocity  = glm::cross(spin, arm);
    Seen seen;
    listen(game, seen);

    game.run(2);

    REQUIRE(!seen.collisions.empty());
    const CollisionEvent& landing = seen.collisions.front();
    CHECK(landing.phase == ContactPhase::Began);
    CHECK(landing.speed > 2.5f);
    CHECK(landing.point.x > 0.5f);
}

TEST("a body publishes what holds it up and what blocks it") {
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addFloor(scene);
    const EntityId wall  = addBody(
        scene,
        {1.0f, 1.0f, 0.0f},
        box({0.5f, 1.0f, 2.0f}),
        Physics::Motion::Static
    );
    const EntityId crate = addCrate(scene, {0.0f, 0.5f, 0.0f});
    const EntityId alone = addCrate(scene, {-6.0f, 0.5f, 0.0f});
    const EntityId air   = addCrate(scene, {-6.0f, 50.0f, 0.0f});
    bodyOf(scene, crate).canSleep = false;

    game.run(30, [&](int) { bodyOf(scene, crate).linearVelocity.x = 1.0f; });

    const Rigidbody& pressed = bodyOf(scene, crate);
    CHECK(pressed.supportBody == floor);
    CHECK_NEAR(pressed.supportNormal, glm::vec3(0.0f, 1.0f, 0.0f), 1e-3f);
    CHECK_NEAR(pressed.blockNormal, glm::vec3(-1.0f, 0.0f, 0.0f), 1e-3f);
    CHECK(bodyOf(scene, alone).supportBody);
    CHECK_NEAR(bodyOf(scene, alone).blockNormal, glm::vec3(0.0f, 1.0f, 0.0f), 1e-3f);
    CHECK(!bodyOf(scene, air).supportBody);
    (void)wall;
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


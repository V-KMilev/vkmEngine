// A capsule that walks, climbs steps, jumps, and rides what it stands on.

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "ecs/component/physics/character_controller.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

EntityId addCharacter(Scene& scene, const glm::vec3& feet, float radius = 0.3f) {
    const EntityId id = addBody(
        scene,
        feet + glm::vec3(0.0f, 3.0f * radius, 0.0f),
        capsule(radius, 2.0f * radius)
    );
    Rigidbody& body   = bodyOf(scene, id);
    body.mass           = 70.0f;
    body.freezeRotation = true;
    body.canSleep       = false;
    scene.add(id, CharacterController{});
    return id;
}

CharacterController& controllerOf(Scene& scene, EntityId id) { return scene.get<CharacterController>(id); }
float feetOf(Scene& scene, EntityId id) {
    const ColliderPart& part = scene.get<Collider>(id).parts[0];
    return positionOf(scene, id).y + part.center.y - part.halfHeight - part.radius;
}

struct Longest {
    int  now  = 0;
    int  most = 0;
    void tick(bool ticked) {
        now  = ticked ? now + 1 : 0;
        most = std::max(most, now);
    }
};

} // namespace

TEST("a character walks at the speed asked, stays grounded and slides along a wall") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    addBody(
        scene,
        {6.0f, 1.0f, 0.0f},
        box({0.25f, 1.0f, 6.0f}),
        Physics::Motion::Static,
        glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 1.0f, 0.0f))
    );
    const EntityId walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    controllerOf(scene, walker).moveInput = {3.0f, 0.0f, 0.0f};

    bool alwaysGrounded = true;
    float speedAt1s     = 0.0f;
    game.run(240, [&](int frame) {
        if (frame > 10) alwaysGrounded = alwaysGrounded && controllerOf(scene, walker).grounded;
        if (frame == 60) speedAt1s = controllerOf(scene, walker).measuredSpeed;
    });

    CHECK(alwaysGrounded);
    CHECK_NEAR(speedAt1s, 3.0f, 0.05f);
    CHECK_NEAR(feetOf(scene, walker), 0.0f, 0.02f);
    const glm::vec3 across = glm::angleAxis(
        glm::radians(30.0f),
        glm::vec3(0.0f, 1.0f, 0.0f)
    ) * glm::vec3(1.0f, 0.0f, 0.0f);
    CHECK(glm::dot(positionOf(scene, walker) - glm::vec3(6.0f, 0.9f, 0.0f), across) < -0.5f);
    CHECK(std::fabs(positionOf(scene, walker).z) > 1.0f);
}

TEST("a character climbs a slope just within its limit, and not one just past it") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // A ramp 10 m long that rises from the floor at x = 1.
    auto ramp = [&](float z, float degrees) {
        const float a = glm::radians(degrees);
        const glm::quat tip = glm::angleAxis(a, glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 middle(1.0f + 5.0f * std::cos(a), 5.0f * std::sin(a), z);
        addBody(
            scene,
            middle + tip * glm::vec3(0.0f, -0.25f, 0.0f),
            box({5.0f, 0.25f, 1.5f}),
            Physics::Motion::Static,
            tip
        );
    };
    // Two degrees either side of maxSlopeAngle.
    const float limit = CharacterController{}.maxSlopeAngle;
    ramp(-3.0f, limit - 2.0f);
    ramp(3.0f, limit + 2.0f);
    const EntityId gentle = addCharacter(scene, {0.0f, 0.0f, -3.0f});
    const EntityId steep  = addCharacter(scene, {0.0f, 0.0f, 3.0f});
    controllerOf(scene, gentle).moveInput = {2.0f, 0.0f, 0.0f};
    controllerOf(scene, steep).moveInput  = {2.0f, 0.0f, 0.0f};

    float steepHighest = 0.0f;
    game.run(180, [&](int) { steepHighest = std::max(steepHighest, feetOf(scene, steep)); });

    // Two seconds and more on the ramp at 2 m/s climb well over 1.5 m.
    CHECK(feetOf(scene, gentle) > 1.5f);
    CHECK(controllerOf(scene, gentle).grounded);
    // It neither walks up nor mounts it as a step.
    CHECK(steepHighest < controllerOf(scene, steep).stepHeight);
    CHECK_NEAR(feetOf(scene, steep), 0.0f, 0.03f);
    CHECK(positionOf(scene, steep).x < 1.5f);
}

TEST("a character jumps when asked from the ground, and not in the air") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId jumper = addCharacter(scene, {0.0f, 0.0f, 0.0f});

    float peak       = 0.0f;
    float secondPeak = 0.0f;
    bool jumpingSeen = false;
    game.run(150, [&](int frame) {
        CharacterController& c = controllerOf(scene, jumper);
        if (frame == 20 || frame == 30) c.jumpRequested = true;  // The second request comes in mid-air.
        jumpingSeen = jumpingSeen || c.jumping;
        if (frame < 100) peak = std::max(peak, feetOf(scene, jumper));
        else secondPeak = std::max(secondPeak, feetOf(scene, jumper));
    });

    // v^2 / 2g at 5 m/s.
    CHECK_NEAR(peak, 1.27f, 0.1f);
    CHECK(jumpingSeen);
    CHECK(secondPeak < 0.05f);
    CHECK(controllerOf(scene, jumper).grounded);
}

TEST("a character knocked off its ground faster than a contact bounces is thrown, and one knocked slower stays on it") {
    for (const bool thrown : {false, true}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const EntityId knocked = addCharacter(scene, {0.0f, 0.0f, 0.0f});

        const float speed = (thrown ? 1.25f : 0.8f) * Physics::RESTITUTION_THRESHOLD;
        bool  left = false;
        float peak = 0.0f;
        game.run(90, [&](int frame) {
            if (frame == 30) bodyOf(scene, knocked).linearVelocity.y = speed;
            if (frame <= 30) return;
            left = left || !controllerOf(scene, knocked).grounded;
            peak = std::max(peak, feetOf(scene, knocked));
        });

        CHECK(left == thrown);
        CHECK(controllerOf(scene, knocked).grounded);
        // A character that is kept rises only in the one tick before its controller takes the knock back.
        if (!thrown) CHECK(peak <= speed / 60.0f);
        else CHECK_NEAR(peak, speed * speed / (2.0f * 9.81f), 0.01f);
    }
}

TEST("a character keeps its feet on ground that sinks under it less than a landing is lifted, and falls to what sank further") {
    // The most that vkmPhysics lifts a body out of its ground in one tick.
    const float lift = Physics::MAX_RECOVERY_SPEED / 60.0f;
    for (const float share : {0.8f, 2.0f}) {
        Game game;
        Scene& scene = game.scene();
        const EntityId floor = addFloor(scene);
        const EntityId still = addCharacter(scene, {0.0f, 0.0f, 0.0f});

        bool left = false;
        game.run(90, [&](int frame) {
            if (frame == 30) scene.get<Transform>(floor).position.y -= share * lift;
            if (frame > 30) left = left || !controllerOf(scene, still).grounded;
        });

        CHECK(left == (share > 1.0f));
        CHECK_NEAR(feetOf(scene, still), -share * lift, 0.01f);
    }
}

TEST("a character mounts a curb just under or at its step height and stops at one just over, narrow or wide") {
    for (const float radius : {0.2f, 2.0f}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        // Over the capsule's round end, so that a curb's edge meets its straight side as a wall.
        const float stepHeight = 2.0f * radius;
        const float front      = 2.0f * radius + 1.0f;
        std::vector<EntityId> walkers;
        for (const float share : {0.95f, 1.0f, 1.05f}) {
            const float z = (static_cast<float>(walkers.size()) - 1.0f) * (3.0f * radius + 3.0f);
            const glm::vec3 half(5.0f, share * stepHeight / 2.0f, 1.5f * radius + 0.5f);
            addBody(scene, {front + half.x, half.y, z}, box(half), Physics::Motion::Static);
            const EntityId walker = addCharacter(scene, {0.0f, 0.0f, z}, radius);
            controllerOf(scene, walker).stepHeight = stepHeight;
            controllerOf(scene, walker).moveInput  = {3.0f, 0.0f, 0.0f};
            walkers.push_back(walker);
        }

        game.run(150);

        for (size_t i = 0; i < 2; ++i) {
            CHECK_NEAR(feetOf(scene, walkers[i]), (i == 0 ? 0.95f : 1.0f) * stepHeight, 0.03f);
            CHECK(positionOf(scene, walkers[i]).x > front);
        }
        CHECK_NEAR(feetOf(scene, walkers[2]), 0.0f, 0.03f);
        CHECK(positionOf(scene, walkers[2]).x < front);
    }
}

TEST("a climb takes longer for a longer stepClimbTime, and one that a ceiling stops ends at the first tick it brings no higher") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    for (const float z : {-6.0f, -3.0f, 3.0f}) {
        addBody(scene, {5.0f, 0.15f, z}, box({2.0f, 0.15f, 1.0f}), Physics::Motion::Static);
    }
    // A ceiling 5 cm over the head of one standing on the floor, so it cannot stand on the curb.
    addBody(scene, {3.5f, 2.1f, 3.0f}, box({3.5f, 0.25f, 1.0f}), Physics::Motion::Static);
    const EntityId quick   = addCharacter(scene, {0.0f, 0.0f, -6.0f});
    const EntityId slow    = addCharacter(scene, {0.0f, 0.0f, -3.0f});
    const EntityId blocked = addCharacter(scene, {0.0f, 0.0f, 3.0f});
    controllerOf(scene, slow).stepClimbTime = 4.0f * controllerOf(scene, quick).stepClimbTime;
    for (const EntityId walker : {quick, slow, blocked}) {
        controllerOf(scene, walker).moveInput = {2.0f, 0.0f, 0.0f};
    }

    Longest quickClimb, slowClimb, blockedClimb;
    game.run(150, [&](int) {
        quickClimb.tick(controllerOf(scene, quick).stepping);
        slowClimb.tick(controllerOf(scene, slow).stepping);
        blockedClimb.tick(controllerOf(scene, blocked).stepping);
    });

    CHECK_NEAR(feetOf(scene, quick), 0.3f, 0.03f);
    CHECK_NEAR(feetOf(scene, slow), 0.3f, 0.03f);
    CHECK(slowClimb.most > quickClimb.most);
    CHECK(blockedClimb.most > 0);
    // A whole climb's ticks.
    const float climbTime = controllerOf(scene, blocked).stepClimbTime;
    CHECK(blockedClimb.most <= static_cast<int>(std::ceil(climbTime * 60.0f)));
    CHECK(positionOf(scene, blocked).x < 3.0f);
}

TEST("a crouched character stands beside a wall it touches, and not under a ceiling's edge that reaches over its side by a hair, narrow or wide") {
    // Deeper than a body rests in what holds it, 2.5 mm, and under a twentieth of the narrowest radius tried.
    constexpr float HAIR = 0.005f;
    for (const float radius : {0.2f, 2.0f}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const float apart = 3.0f * radius + 1.0f;
        const EntityId byWall    = addCharacter(scene, {0.0f, 0.0f, -apart}, radius);
        const EntityId underEdge = addCharacter(scene, {0.0f, 0.0f, apart}, radius);
        // Its face touches the capsule's side.
        addBody(
            scene,
            {-radius - 0.5f, 4.0f * radius, -apart},
            box({0.5f, 4.0f * radius, 2.0f * radius}),
            Physics::Motion::Static
        );
        for (const EntityId id : {byWall, underEdge}) {
            controllerOf(scene, id).crouchHeight = 4.0f * radius;
            controllerOf(scene, id).crouching    = true;
        }

        bool shortUnder = false;
        game.run(60, [&](int frame) {
            // Between the crouched top, at 4 radii, and the standing one, at 6.
            const glm::vec3 half(1.0f, 0.25f, 2.0f * radius);
            const glm::vec3 at(radius - HAIR + half.x, 5.0f * radius + half.y, apart);
            if (frame == 20) addBody(scene, at, box(half), Physics::Motion::Static);
            if (frame == 30) {
                shortUnder = controllerOf(scene, underEdge).crouched;
                for (const EntityId id : {byWall, underEdge}) controllerOf(scene, id).crouching = false;
            }
        });

        CHECK(shortUnder);
        CHECK(!controllerOf(scene, byWall).crouched);
        CHECK(controllerOf(scene, underEdge).crouched);
    }
}

TEST("only the level part of moveInput steers, on a slope as on the flat") {
    // A ramp at 30 degrees from x = 1.
    const auto measured = [](const glm::vec3& asked) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const float a = glm::radians(30.0f);
        const glm::quat tip = glm::angleAxis(a, glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 middle(1.0f + 5.0f * std::cos(a), 5.0f * std::sin(a), 0.0f);
        addBody(
            scene,
            middle + tip * glm::vec3(0.0f, -0.25f, 0.0f),
            box({5.0f, 0.25f, 1.5f}),
            Physics::Motion::Static,
            tip
        );
        const EntityId walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        controllerOf(scene, walker).moveInput = asked;
        game.run(90);
        return std::make_pair(controllerOf(scene, walker).measuredSpeed, positionOf(scene, walker));
    };

    const auto level = measured({2.0f, 0.0f, 0.0f});
    CHECK(level.second.y > 1.0f);
    CHECK(measured({2.0f, 1.5f, 0.0f}) == level);
    CHECK(measured({2.0f, -1.5f, 0.0f}) == level);
}

TEST("a character rides a moving platform, and turns with a turning one") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene, -5.0f);
    const EntityId deck = addBody(
        scene,
        {0.0f, -0.25f, 0.0f},
        box({3.0f, 0.25f, 3.0f}),
        Physics::Motion::Kinematic
    );
    const EntityId wheel = addBody(
        scene,
        {20.0f, -0.25f, 0.0f},
        box({4.0f, 0.25f, 4.0f}),
        Physics::Motion::Kinematic
    );
    const EntityId rider = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    const EntityId spun  = addCharacter(scene, {22.0f, 0.0f, 0.0f});

    const float speed = 1.5f, spin = 0.5f;
    game.run(120, [&](int frame) {
        const float t = frame / 60.0f;
        // The physics measures their speed from their poses.
        scene.get<Transform>(deck).position.x = speed * t;
        scene.get<Transform>(wheel).rotation  = glm::angleAxis(spin * t, glm::vec3(0.0f, 1.0f, 0.0f));
    });

    // In two seconds the deck moved 3 m, and the wheel turned by a radian, with its rider 2 m from its center.
    CHECK_NEAR(positionOf(scene, rider).x, 3.0f, 0.1f);
    CHECK(controllerOf(scene, rider).grounded);
    CHECK_NEAR(controllerOf(scene, rider).groundVelocity, glm::vec3(speed, 0.0f, 0.0f), 0.05f);
    const glm::vec3 round = positionOf(scene, spun) - glm::vec3(20.0f, 0.0f, 0.0f);
    CHECK_NEAR(glm::length(glm::vec2(round.x, round.z)), 2.0f, 0.1f);
    CHECK_NEAR(std::atan2(-round.z, round.x), 1.0f, 0.1f);
    CHECK_NEAR(controllerOf(scene, spun).groundSpin, spin, 0.01f);
}

TEST("a crouching character shortens with its feet in place and stands once there is room") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // A ceiling at 1.4 m, over x > 2.
    addBody(scene, {5.0f, 1.65f, 0.0f}, box({3.0f, 0.25f, 2.0f}), Physics::Motion::Static);
    const EntityId crouched = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    controllerOf(scene, crouched).crouchHeight = 1.0f;

    bool shortUnder = false, staysShort = false;
    game.run(300, [&](int frame) {
        CharacterController& c = controllerOf(scene, crouched);
        if (frame == 10) {
            c.crouching = true;
            c.moveInput = {2.0f, 0.0f, 0.0f};
        }
        if (frame == 100) {
            shortUnder  = c.crouched && scene.get<Collider>(crouched).parts[0].halfHeight < 0.3f;
            c.crouching = false;
            c.moveInput = {0.0f, 0.0f, 0.0f};
        }
        if (frame == 150) {
            staysShort  = c.crouched;
            c.moveInput = {-3.0f, 0.0f, 0.0f};
        }
    });

    CHECK(shortUnder);
    CHECK(staysShort);
    CHECK(!controllerOf(scene, crouched).crouched);
    CHECK_NEAR(scene.get<Collider>(crouched).parts[0].halfHeight, 0.6f, 1e-4f);
    CHECK(std::fabs(feetOf(scene, crouched)) < 0.03f);
}

TEST("characters are stepped in slot order, so one riding another moves alike whatever order they were made in") {
    // The lower of two stacked characters walks off. The rider takes its velocity, so the order of the steps matters.
    const auto ride = [](bool riderFirst) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const EntityId walker = scene.createEntity();
        const EntityId rider  = scene.createEntity();
        // The stores hold the two in either order, and the slots stay the same.
        std::vector<EntityId> order = {walker, rider};
        if (riderFirst) std::swap(order[0], order[1]);
        for (const EntityId id : order) {
            const float feet = id == rider ? 1.8f : 0.0f;
            Transform at;
            at.position = {0.0f, feet + 0.9f, 0.0f};
            scene.add(id, at);
            Rigidbody body;
            body.mass           = 70.0f;
            body.freezeRotation = true;
            body.canSleep       = false;
            scene.add(id, body);
            Collider collider;
            collider.parts = {capsule(0.3f, 0.6f)};
            scene.add(id, collider);
            scene.add(id, CharacterController{});
        }
        game.run(40, [&](int frame) {
            if (frame == 10) controllerOf(scene, walker).moveInput = {2.0f, 0.0f, 0.0f};
        });
        return positionOf(scene, rider);
    };

    const glm::vec3 walkerFirst = ride(false);
    CHECK(walkerFirst.y > 2.0f);
    CHECK(ride(true) == walkerFirst);
}

TEST("a character held to a face with no input stays where it is held, and falls once let go") {
    Game game;
    Scene& scene = game.scene();
    const EntityId climber = addCharacter(scene, {0.0f, 5.0f, 0.0f});
    float held = 0.0f, stillHeld = 0.0f;
    game.run(180, [&](int frame) {
        if (frame <= 150) {
            CharacterController& cc = controllerOf(scene, climber);
            cc.climbing    = true;
            cc.climbNormal = {0.0f, 0.0f, -1.0f};
        }
        if (frame == 30) held = feetOf(scene, climber);
        if (frame == 150) stillHeld = feetOf(scene, climber);
    });

    CHECK_NEAR(stillHeld, held, 1e-3f);
    CHECK(feetOf(scene, climber) < stillHeld - 0.5f);
}

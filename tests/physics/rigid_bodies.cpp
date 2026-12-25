// Rigid bodies, run through the engine as a game runs them.

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "vkm_platform/threading/thread_pool.h"

#include "core/clock.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/physics_settings.h"
#include "io/project/tick_rate.h"
#include "system/physics/drawn_ahead.h"
#include "system/physics/physics_system.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"
#include "harness/workers.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics  = Vkm::Physics;
namespace Platform = Vkm::Platform;

TEST("a Rigidbody starts as the step's Body does, and reaches it field by field") {
    const Physics::Body authored = physicsBodyOf(Rigidbody{});
    const Physics::Body library;
    CHECK(authored.motion == library.motion);
    CHECK(authored.mass == library.mass);
    CHECK(authored.linearDamping == library.linearDamping);
    CHECK(authored.angularDamping == library.angularDamping);
    CHECK(authored.restitution == library.restitution);
    CHECK(authored.friction == library.friction);
    CHECK(authored.gravityScale == library.gravityScale);
    CHECK(authored.layer == library.layer);
    CHECK(authored.collidesWith == library.collidesWith);
    CHECK(authored.freezeRotation == library.freezeRotation);
    CHECK(authored.canSleep == library.canSleep);

    Rigidbody rb;
    rb.motion          = Physics::Motion::Kinematic;
    rb.mass            = 3.0f;
    rb.linearDamping   = 0.3f;
    rb.angularDamping  = 0.4f;
    rb.restitution     = 0.7f;
    rb.friction        = 0.9f;
    rb.gravityScale    = 2.5f;
    rb.layer           = 1 << 4;
    rb.collidesWith    = 1 << 2;
    rb.freezeRotation  = true;
    rb.canSleep        = false;
    rb.linearVelocity  = {1.0f, 2.0f, 3.0f};
    rb.angularVelocity = {4.0f, 5.0f, 6.0f};
    rb.sleeping        = true;
    rb.sleepTimer      = 0.25f;
    const Physics::Body body = physicsBodyOf(rb);
    CHECK(body.motion == Physics::Motion::Kinematic);
    CHECK(body.mass == 3.0f);
    CHECK(body.linearDamping == 0.3f);
    CHECK(body.angularDamping == 0.4f);
    CHECK(body.restitution == 0.7f);
    CHECK(body.friction == 0.9f);
    CHECK(body.gravityScale == 2.5f);
    CHECK(body.layer == 1 << 4);
    CHECK(body.collidesWith == 1 << 2);
    CHECK(body.freezeRotation);
    CHECK(!body.canSleep);
    CHECK(body.linearVelocity == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(body.angularVelocity == glm::vec3(4.0f, 5.0f, 6.0f));
    CHECK(body.sleeping);
    CHECK(body.sleepTimer == 0.25f);
}

TEST("a kinematic body goes where it is put, never pushed back by what is in its way") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId pusher = addBody(
        scene,
        {-3.0f, 0.5f, 0.0f},
        box(glm::vec3(0.5f)),
        Physics::Motion::Kinematic
    );
    const EntityId crate = addCrate(scene, {0.0f, 0.5f, 0.0f});
    bodyOf(scene, crate).mass = 50.0f;

    // Gameplay sets its pose each tick, and the physics measures its velocity from that.
    const float speed = 2.0f;
    bool onPath = true;
    game.run(150, [&](int frame) {
        Transform& at = scene.get<Transform>(pusher);
        onPath        = onPath && std::fabs(at.position.x - (-3.0f + speed * (frame - 1) / 60.0f)) < 1e-4f;
        at.position.x = -3.0f + speed * frame / 60.0f;
    });

    CHECK(onPath);
    CHECK_NEAR(bodyOf(scene, pusher).linearVelocity, glm::vec3(speed, 0.0f, 0.0f), 1e-3f);
    CHECK_NEAR(positionOf(scene, pusher).y, 0.5f, 1e-5f);
}

TEST("a kinematic body moves at the speed its pose does, and one put somewhere moves at none") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId lift = addBody(scene, glm::vec3(0.0f), box(glm::vec3(1.0f)), Physics::Motion::Kinematic);
    PhysicsSystem physics;
    frame.tick(physics);
    const float step = frame.clock.fixedStep();

    // Half a meter a second up, and a quarter of a radian a second around.
    scene.get<Transform>(lift).position.y = 0.5f * step;
    scene.get<Transform>(lift).rotation   = glm::angleAxis(0.25f * step, glm::vec3(0.0f, 1.0f, 0.0f));
    frame.tick(physics);
    const Rigidbody moving = bodyOf(scene, lift);

    scene.get<Transform>(lift).position.y = 40.0f;
    Rigidbody::markTeleport(bodyOf(scene, lift));
    frame.tick(physics);
    const Rigidbody teleported = bodyOf(scene, lift);

    frame.tick(physics);

    CHECK_NEAR(moving.linearVelocity, glm::vec3(0.0f, 0.5f, 0.0f), 1e-4f);
    CHECK_NEAR(moving.angularVelocity, glm::vec3(0.0f, 0.25f, 0.0f), 1e-4f);
    CHECK(teleported.linearVelocity == glm::vec3(0.0f));
    CHECK(teleported.angularVelocity == glm::vec3(0.0f));
    CHECK(bodyOf(scene, lift).linearVelocity == glm::vec3(0.0f));
}

TEST("a dynamic body put somewhere by its Transform goes on from there at the velocities it is given, with nothing to mark") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId crate = addCrate(scene, glm::vec3(0.0f));
    bodyOf(scene, crate).gravityScale   = 0.0f;
    bodyOf(scene, crate).linearVelocity = {2.0f, 0.0f, 0.0f};
    PhysicsSystem physics;
    frame.tick(physics, 30);
    REQUIRE(positionOf(scene, crate).x > 0.5f);

    scene.get<Transform>(crate).position = {0.0f, 40.0f, 0.0f};
    bodyOf(scene, crate).linearVelocity  = glm::vec3(0.0f);
    frame.tick(physics);

    CHECK_NEAR(positionOf(scene, crate), glm::vec3(0.0f, 40.0f, 0.0f), 1e-6f);
    CHECK(bodyOf(scene, crate).linearVelocity == glm::vec3(0.0f));
}

TEST("the scene's gravity points where it says") {
    Game game;
    const EntityId crate = addCrate(game.scene(), {0.0f, 0.0f, 0.0f});
    game.scene().physics().gravity = {4.0f, 0.0f, 0.0f};

    game.run(60);

    CHECK_NEAR(positionOf(game.scene(), crate), glm::vec3(2.0f, 0.0f, 0.0f), 0.05f);
}

TEST("sub-steps a scene asks outside their range run as the nearest end of it, and are said once, and a scene starts at vkmPhysics' own") {
    // Where the top of a short stack is, a second after it was dropped at this many sub-steps.
    const auto topAt = [](int subSteps) {
        Game game;
        Scene& scene = game.scene();
        scene.physics().subSteps = subSteps;
        addFloor(scene);
        EntityId top;
        for (int i = 0; i < 3; ++i) top = addCrate(scene, {0.0f, 0.6f + 1.05f * i, 0.0f});
        game.run(60);
        return positionOf(scene, top);
    };
    const int least = Physics::MIN_SUB_STEPS;
    const int most  = PhysicsSettings::MAX_SUB_STEPS;

    CHECK(PhysicsSettings{}.subSteps == Physics::StepParams{}.subSteps);
    CHECK(topAt(least - 1) == topAt(least));
    CHECK(topAt(-5) == topAt(least));
    CHECK(topAt(most * 30) == topAt(most));
    CHECK(countInLog("sub-steps a step is outside") == 3);
}

TEST("a tick longer than vkmPhysics takes is stepped in equal steps, down to the least tick rate a project may have") {
    constexpr float SECONDS = 1.0f;
    const auto fallenAt = [&](uint32_t tickRate) {
        Game game(tickRate);
        const EntityId crate = addCrate(game.scene(), {0.0f, 3.0f, 0.0f});
        game.run(static_cast<int>(SECONDS * static_cast<float>(tickRate)));
        return positionOf(game.scene(), crate).y;
    };

    // A step puts a body g t dt / 2 below free fall, so two tick rates differ by no more than that at MAX_DT.
    const float lag  = 9.81f * SECONDS * Physics::MAX_DT / 2.0f;
    const float at60 = fallenAt(60);
    CHECK(at60 < 3.0f - 9.81f * SECONDS * SECONDS / 2.0f + lag);
    for (const uint32_t tickRate : {50u, 30u, Config::MIN_TICK_RATE}) {
        CHECK(std::abs(fallenAt(tickRate) - at60) <= lag);
    }
    CHECK(countInLog("the physics does not step") == 0);
}

TEST("a body that falls asleep in the first of a tick's steps stays where that step left it") {
    // It rolls too slowly to stay awake. In one of the two runs it falls asleep in the first of a tick's two steps.
    for (const float rested : {0.0f, Physics::MAX_DT}) {
        World frame;
        Scene& scene = frame.scene;
        frame.clock.setTickRate(30);
        addFloor(scene);
        const EntityId ball = addBody(scene, {0.0f, 0.5f, 0.0f}, capsule(0.5f, 0.0f));
        bodyOf(scene, ball).linearVelocity  = {0.02f, 0.0f, 0.0f};
        bodyOf(scene, ball).angularVelocity = {0.0f, 0.0f, -0.04f};
        bodyOf(scene, ball).sleepTimer      = rested;
        PhysicsSystem physics;
        for (int tick = 0; tick < 60 && !bodyOf(scene, ball).sleeping; ++tick) {
            frame.tick(physics);
            CHECK(positionOf(scene, ball) == bodyOf(scene, ball).tickPosition);
        }
        CHECK(bodyOf(scene, ball).sleeping);
    }
}

TEST("a kinematic body moved in a tick of several steps carries what rides it the whole way") {
    constexpr float RISE = 1.0f;  // In m/s.
    const uint32_t  rate = Config::MIN_TICK_RATE;
    Game game(rate);
    Scene& scene = game.scene();
    const EntityId deck = addBody(
        scene,
        glm::vec3(0.0f),
        box({4.0f, 0.5f, 4.0f}),
        Physics::Motion::Kinematic
    );
    const EntityId crate = addCrate(scene, {0.0f, 1.0f, 0.0f});

    // The deck stands for a second and then rises for two, by at most RISE * MAX_DT a step.
    float worst = 0.0f;
    game.run(static_cast<int>(3 * rate), [&](int frame) {
        const float deckTop = positionOf(scene, deck).y + 0.5f;
        worst = std::max(worst, std::abs(positionOf(scene, crate).y - 0.5f - deckTop));
        if (frame <= static_cast<int>(rate)) return;
        scene.get<Transform>(deck).position.y += RISE / static_cast<float>(rate);
    });
    CHECK(positionOf(scene, deck).y > RISE);
    CHECK(worst <= RISE * Physics::MAX_DT);
}

TEST("a dynamic body falls, comes to rest on a static floor and sleeps, at its collider's own size: the Transform's scale changes nothing") {
    Game game;
    addFloor(game.scene());
    const EntityId crate = addCrate(game.scene(), {0.0f, 3.0f, 0.0f});
    game.scene().get<Transform>(crate).scale = glm::vec3(3.0f);

    game.run(240);

    CHECK_NEAR(positionOf(game.scene(), crate), glm::vec3(0.0f, 0.5f, 0.0f), 0.01f);
    CHECK(glm::length(bodyOf(game.scene(), crate).linearVelocity) < 0.01f);
    CHECK(bodyOf(game.scene(), crate).sleeping);
}

namespace {

constexpr float BELT = 1.0f;

// A static belt turned a quarter about up, so that its own +X runs along the world's -Z, running at BELT; a stop across its far end, whose face is at z -2; and a crate set on it at z 2.
EntityId addBeltAndCrate(Scene& scene, EntityId& belt) {
    const glm::quat turned = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    belt = addBody(scene, {0.0f, -0.5f, 0.0f}, box({4.0f, 0.5f, 1.0f}), Physics::Motion::Static, turned);
    bodyOf(scene, belt).surfaceVelocity = {BELT, 0.0f, 0.0f};
    addBody(scene, {0.0f, 1.0f, -2.5f}, box({1.0f, 1.0f, 0.5f}), Physics::Motion::Static);
    return addCrate(scene, {0.0f, 0.5f, 2.0f});
}

} // namespace

TEST("a crate on a belt goes the way the belt's own axes run, turned with it, at the belt's speed, and a stop at its end holds it awake") {
    Game game;
    Scene& scene = game.scene();
    EntityId belt;
    const EntityId crate = addBeltAndCrate(scene, belt);
    float from = 0.0f;
    bool slept = false;
    game.run(360, [&](int frame) {
        if (frame == 60) from = positionOf(scene, crate).z;
        if (frame == 120) CHECK_NEAR(positionOf(scene, crate).z - from, -BELT, 0.01f);
        slept = slept || bodyOf(scene, crate).sleeping;
    });
    CHECK(std::fabs(positionOf(scene, crate).x) < 0.01f);
    CHECK_NEAR(positionOf(scene, crate).z, -1.5f, 0.01f);
    CHECK(glm::length(bodyOf(scene, crate).linearVelocity) < 0.01f);
    CHECK(!slept);
}

TEST("a belt turned off lets the crate that a stop holds on it sleep, and turned on again wakes it") {
    Game game;
    Scene& scene = game.scene();
    EntityId belt;
    const EntityId crate = addBeltAndCrate(scene, belt);
    bool awakeRunning    = false, asleepOff = false;
    game.run(421, [&](int frame) {
        if (frame == 300) {
            awakeRunning = !bodyOf(scene, crate).sleeping;
            bodyOf(scene, belt).surfaceVelocity = glm::vec3(0.0f);
        }
        if (frame == 420) {
            asleepOff = bodyOf(scene, crate).sleeping;
            bodyOf(scene, belt).surfaceVelocity = {BELT, 0.0f, 0.0f};
        }
    });
    CHECK(awakeRunning);
    CHECK(asleepOff);
    CHECK(!bodyOf(scene, crate).sleeping);
}

TEST("a body whose speed is not a number is left out of the physics, said once, and the rest still fall") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId broken = addCrate(scene, {3.0f, 4.0f, 0.0f});
    bodyOf(scene, broken).linearVelocity = glm::vec3(std::nanf(""), 0.0f, 0.0f);
    const EntityId crate = addCrate(scene, {0.0f, 4.0f, 0.0f});

    game.run(180);

    CHECK(positionOf(scene, broken) == glm::vec3(3.0f, 4.0f, 0.0f));
    CHECK_NEAR(positionOf(scene, crate).y, 0.5f, 0.02f);
    CHECK(countInLog("NaN") == 1);
}

TEST("a body under a moved parent rests where the world puts it, its Transform kept the parent's") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId parent = scene.createEntity();
    Transform at;
    at.position = {10.0f, 0.0f, 0.0f};
    scene.add(parent, at);
    const EntityId crate = addCrate(scene, {0.0f, 3.0f, 0.0f});
    HierarchyOperations::setParent(scene, crate, parent);

    game.run(180);

    CHECK_NEAR(positionOf(scene, crate), glm::vec3(0.0f, 0.5f, 0.0f), 0.01f);
    CHECK_NEAR(glm::vec3(scene.get<WorldTransform>(crate).model[3]), glm::vec3(10.0f, 0.5f, 0.0f), 0.01f);
}

TEST("a body is drawn between ticks where the tick's steps carry it, one they move turning about its mass's center, at any tick rate and sub-steps") {
    const int subStepsTried[] = {Physics::MIN_SUB_STEPS, PhysicsSettings::MAX_SUB_STEPS};
    for (const uint32_t rate : {64u, Config::MIN_TICK_RATE}) {
        for (const int subSteps : subStepsTried) {
            World frame;
            Scene& scene = frame.scene;
            frame.clock.setTickRate(rate);
            scene.physics().subSteps = subSteps;
            const float tick = frame.clock.fixedStep();
            // Its center of mass is a meter from its origin. It turns about that center at 20 rad/s and drifts at 1 m/s.
            const glm::vec3 offset(1.0f, 0.0f, 0.0f);
            const EntityId spun = addBody(scene, glm::vec3(0.0f, 5.0f, 0.0f), box(glm::vec3(0.25f), offset));
            bodyOf(scene, spun).gravityScale    = 0.0f;
            bodyOf(scene, spun).linearDamping   = 0.0f;
            bodyOf(scene, spun).angularDamping  = 0.0f;
            bodyOf(scene, spun).angularVelocity = {0.0f, 20.0f, 0.0f};
            bodyOf(scene, spun).linearVelocity  = {1.0f, 0.0f, 20.0f};
            // The lift goes on at its velocity. The step leaves the other body out, so it stays.
            const glm::vec3 liftAt(5.0f, 0.0f, 0.0f);
            const EntityId lift = addBody(scene, liftAt, box(glm::vec3(0.5f)), Physics::Motion::Kinematic);
            bodyOf(scene, lift).linearVelocity = {0.0f, 2.0f, 0.0f};
            const EntityId unfit = addBody(scene, glm::vec3(-5.0f, 0.0f, 0.0f), box(glm::vec3(0.5f)));
            bodyOf(scene, unfit).mass           = 0.0f;
            bodyOf(scene, unfit).linearVelocity = {1.0f, 0.0f, 0.0f};

            // Part of the way into the tick. The center of mass has gone straight on. The tolerance is the float rounding of the sub-steps.
            DrawnAhead ahead;
            const float part = 0.4f * tick;
            ahead.carry(scene, frame.net, part, tick);
            const Transform between = scene.get<Transform>(spun);
            ahead.putBack(scene);
            const Physics::StepParams steps = stepParamsOf(scene.physics(), tick);
            const float moves    = std::ceil(part / steps.dt) * static_cast<float>(steps.subSteps);
            const float rounding = 4.0f * moves * std::numeric_limits<float>::epsilon();
            const glm::vec3 center = between.position + between.rotation * offset;
            const glm::vec3 straight(1.0f + part, 5.0f, 0.0f);
            CHECK_NEAR(center, straight, rounding * (glm::length(straight) + glm::length(offset)));
            const glm::quat turned = glm::angleAxis(20.0f * part, glm::vec3(0.0f, 1.0f, 0.0f));
            const glm::vec4 off(
                between.rotation.x - turned.x,
                between.rotation.y - turned.y,
                between.rotation.z - turned.z,
                between.rotation.w - turned.w
            );
            CHECK(glm::length(off) <= rounding);

            // A whole tick ahead is the same to the bit, because a coast takes the same steps for a body that nothing touches.
            ahead.carry(scene, frame.net, tick, tick);
            const Transform drawn = scene.get<Transform>(spun);
            CHECK_NEAR(positionOf(scene, lift), liftAt + glm::vec3(0.0f, 2.0f * tick, 0.0f), 1e-6f);
            CHECK(positionOf(scene, unfit) == glm::vec3(-5.0f, 0.0f, 0.0f));
            ahead.putBack(scene);
            CHECK(positionOf(scene, spun) == glm::vec3(0.0f, 5.0f, 0.0f));

            scene.destroyEntity(unfit);
            PhysicsSystem physics;
            frame.tick(physics);
            const Transform ticked = scene.get<Transform>(spun);
            CHECK(glm::distance(ticked.position, glm::vec3(0.0f, 5.0f, 0.0f)) > 0.1f);
            CHECK(drawn.position == ticked.position);
            CHECK(drawn.rotation == ticked.rotation);
        }
    }
}

TEST("a body drawn between ticks falls where nothing held it at its tick, as the tick's steps carry it, and one resting on a floor is drawn where it rests") {
    World frame;
    Scene& scene     = frame.scene;
    const float tick = frame.clock.fixedStep();
    addFloor(scene);
    // Kept awake, so that the coast moves it.
    const EntityId resting = addCrate(scene, {0.0f, 0.5f, 0.0f});
    bodyOf(scene, resting).canSleep = false;
    const EntityId falling = addCrate(scene, {5.0f, 20.0f, 0.0f});
    PhysicsSystem physics;
    frame.tick(physics, 30);
    CHECK(bodyOf(scene, resting).held);
    CHECK(!bodyOf(scene, falling).held);

    DrawnAhead ahead;
    ahead.carry(scene, frame.net, tick, tick);
    const glm::vec3 fallingDrawn = positionOf(scene, falling);
    const glm::vec3 restingDrawn = positionOf(scene, resting);
    ahead.putBack(scene);
    const glm::vec3 restingAt = positionOf(scene, resting);
    frame.tick(physics);

    // A whole tick ahead, the falling crate is the same to the bit. The resting one is not pulled into its floor, where a tick's pull would sink it by half of g tick squared.
    CHECK(fallingDrawn == positionOf(scene, falling));
    const float sink = 0.5f * glm::length(scene.physics().gravity) * tick * tick;
    CHECK(restingDrawn.y > restingAt.y - 0.5f * sink);
}

TEST("a body under a parent is drawn between ticks where the tick's steps carry it in the world, and put back under its parent") {
    World frame;
    Scene& scene = frame.scene;
    const float tick = frame.clock.fixedStep();
    const EntityId parent = scene.createEntity();
    Transform at;
    at.position = {10.0f, 0.0f, 0.0f};
    at.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    scene.add(parent, at);
    const EntityId limb = addBody(scene, glm::vec3(0.0f, 5.0f, 0.0f), box(glm::vec3(0.25f)));
    HierarchyOperations::setParent(scene, limb, parent);
    bodyOf(scene, limb).gravityScale   = 0.0f;
    bodyOf(scene, limb).linearDamping  = 0.0f;
    bodyOf(scene, limb).linearVelocity = {3.0f, 0.0f, 0.0f};
    const Transform local = scene.get<Transform>(limb);

    DrawnAhead ahead;
    ahead.carry(scene, frame.net, tick, tick);
    const glm::vec3 drawn = glm::vec3(HierarchyOperations::computeWorldMatrix(scene, limb)[3]);
    ahead.putBack(scene);
    CHECK(scene.get<Transform>(limb).position == local.position);

    PhysicsSystem physics;
    frame.tick(physics);
    const glm::vec3 ticked = glm::vec3(HierarchyOperations::computeWorldMatrix(scene, limb)[3]);
    CHECK(glm::distance(ticked, glm::vec3(10.0f, 5.0f, 0.0f)) > 0.04f);
    CHECK(drawn == ticked);
}

TEST("a body under a parent scaled to zero waits as it is, in the ticks and drawn between them, and moves on once the parent has a size again") {
    for (const glm::vec3& flat : {glm::vec3(1.0f, 0.0f, 1.0f), glm::vec3(0.0f)}) {
        World frame;
        Scene& scene = frame.scene;
        const float tick = frame.clock.fixedStep();
        const EntityId top = scene.createEntity();
        scene.add(top, Transform{});
        // Turned under the flat one, so that its own matrix has no column of zeros.
        const EntityId parent = scene.createEntity();
        Transform turned;
        turned.position = {10.0f, 0.0f, 0.0f};
        turned.rotation = glm::angleAxis(0.7f, glm::normalize(glm::vec3(1.0f, 2.0f, 0.5f)));
        scene.add(parent, turned);
        HierarchyOperations::setParent(scene, parent, top);
        const EntityId crate = addCrate(scene, {2.0f, 1.0f, 3.0f});
        HierarchyOperations::setParent(scene, crate, parent);
        PhysicsSystem physics;
        frame.tick(physics);
        const Transform left  = scene.get<Transform>(crate);
        const glm::vec3 speed = bodyOf(scene, crate).linearVelocity;

        scene.get<Transform>(top).scale = flat;
        DrawnAhead ahead;
        for (int t = 0; t < 30; ++t) {
            ahead.carry(scene, frame.net, 0.5f * tick, tick);
            CHECK(positionOf(scene, crate) == left.position);
            ahead.putBack(scene);
            frame.tick(physics);
        }
        CHECK(positionOf(scene, crate) == left.position);
        CHECK(scene.get<Transform>(crate).rotation == left.rotation);
        CHECK(bodyOf(scene, crate).linearVelocity == speed);

        scene.get<Transform>(top).scale = glm::vec3(1.0f);
        frame.tick(physics);
        CHECK(bodyOf(scene, crate).linearVelocity.y < speed.y);
        CHECK(positionOf(scene, crate) != left.position);
    }
}

TEST("a falling body below a thing that shrinks by a tenth each tick has a pose of numbers all the way, under a small parent too") {
    for (const float above : {1.0f, 0.01f}) {
        World frame;
        Scene& scene = frame.scene;
        Transform small;
        small.scale = glm::vec3(above);
        const EntityId top = scene.createEntity();
        scene.add(top, small);
        const EntityId thing = scene.createEntity();
        scene.add(thing, Transform{});
        HierarchyOperations::setParent(scene, thing, top);
        const EntityId crate = addCrate(scene, {2.0f, 1.0f, 3.0f});
        HierarchyOperations::setParent(scene, crate, thing);

        PhysicsSystem physics;
        int lost = 0;
        for (int t = 0; t < 400; ++t) {
            scene.get<Transform>(thing).scale *= 0.9f;
            frame.tick(physics);
            lost += !std::isfinite(glm::length(positionOf(scene, crate)));
        }
        CHECK(lost == 0);
    }
}

TEST("a body under a moving body is drawn between ticks halfway to where the next tick puts it, its caller's move or the step's") {
    for (const Physics::Motion motion : {Physics::Motion::Kinematic, Physics::Motion::Dynamic}) {
        World frame;
        Scene& scene = frame.scene;
        frame.clock.setTickRate(30);
        const float tick = frame.clock.fixedStep();
        // A platform at 10 m/s, and a part two meters above it that is fixed to it or drifts by itself at 3 m/s.
        const glm::vec3 speed(10.0f, 0.0f, 0.0f);
        const auto kinematic    = Physics::Motion::Kinematic;
        const EntityId platform = addBody(scene, glm::vec3(0.0f), box(glm::vec3(0.5f)), kinematic);
        const EntityId part     = addBody(scene, {0.0f, 2.0f, 0.0f}, box(glm::vec3(0.25f)), motion);
        HierarchyOperations::setParent(scene, part, platform);
        bodyOf(scene, part).gravityScale  = 0.0f;
        bodyOf(scene, part).linearDamping = 0.0f;
        if (motion == Physics::Motion::Dynamic) bodyOf(scene, part).linearVelocity = {0.0f, 0.0f, 3.0f};
        PhysicsSystem physics;
        const auto tickOn = [&] {
            scene.get<Transform>(platform).position += speed * tick;
            frame.tick(physics);
            return glm::vec3(HierarchyOperations::computeWorldMatrix(scene, part)[3]);
        };
        for (int t = 0; t < 3; ++t) tickOn();
        const glm::vec3 before = tickOn();

        DrawnAhead ahead;
        ahead.carry(scene, frame.net, 0.5f * tick, tick);
        const glm::vec3 drawn = glm::vec3(HierarchyOperations::computeWorldMatrix(scene, part)[3]);
        ahead.putBack(scene);
        const glm::vec3 after = tickOn();

        CHECK(glm::distance(after, before) > 0.3f);
        CHECK_NEAR(drawn, 0.5f * (before + after), 1e-4f);
    }
}

TEST("a body under a mirrored parent keeps its turn from tick to tick, and is drawn a whole tick on where the tick puts it") {
    World frame;
    Scene& scene = frame.scene;
    const float tick = frame.clock.fixedStep();
    const EntityId parent = scene.createEntity();
    Transform mirrored;
    mirrored.rotation = glm::angleAxis(0.7f, glm::normalize(glm::vec3(1.0f, 2.0f, 0.5f)));
    mirrored.scale    = glm::vec3(-1.0f, 1.0f, 1.0f);
    scene.add(parent, mirrored);
    const glm::quat turned = glm::angleAxis(0.9f, glm::normalize(glm::vec3(0.3f, 1.0f, -0.4f)));
    const EntityId crate   = addBody(
        scene,
        {0.0f, 5.0f, 0.0f},
        box(glm::vec3(0.25f)),
        Physics::Motion::Dynamic,
        turned
    );
    HierarchyOperations::setParent(scene, crate, parent);
    bodyOf(scene, crate).gravityScale   = 0.0f;
    bodyOf(scene, crate).linearDamping  = 0.0f;
    bodyOf(scene, crate).linearVelocity = {1.0f, 0.0f, 0.0f};
    const glm::quat local = scene.get<Transform>(crate).rotation;

    PhysicsSystem physics;
    for (int t = 0; t < 3; ++t) {
        frame.tick(physics);
        const glm::quat now = scene.get<Transform>(crate).rotation;
        CHECK(std::abs(glm::dot(now, local)) > 1.0f - 1e-6f);
    }
    DrawnAhead ahead;
    ahead.carry(scene, frame.net, tick, tick);
    const Transform drawn = scene.get<Transform>(crate);
    ahead.putBack(scene);
    frame.tick(physics);
    CHECK(drawn.position == scene.get<Transform>(crate).position);
    CHECK(drawn.rotation == scene.get<Transform>(crate).rotation);
}

TEST("a body a step of a tick carries out of the world waits out the tick's other steps, and is left out where it left and said once") {
    World frame;
    Scene& scene = frame.scene;
    frame.clock.setTickRate(30);
    const glm::vec3 nearEdge(0.0f, -Physics::MAX_EXTENT + 0.1f, 0.0f);
    const EntityId falling = addBody(scene, nearEdge, box(glm::vec3(0.05f)));
    bodyOf(scene, falling).linearVelocity = {0.0f, -30.0f, 0.0f};
    const EntityId crate = addBody(scene, glm::vec3(0.0f, 5.0f, 0.0f), box(glm::vec3(0.5f)));

    // The first of the tick's two steps carries the body out of the world.
    PhysicsSystem physics;
    frame.tick(physics);
    const float step = stepParamsOf(scene.physics(), frame.clock.fixedStep()).dt;
    const float left = positionOf(scene, falling).y;
    CHECK(left < -Physics::MAX_EXTENT);
    CHECK_NEAR(left, -Physics::MAX_EXTENT + 0.1f - 30.0f * step, 0.01f);
    frame.tick(physics);
    frame.tick(physics);
    CHECK(positionOf(scene, falling).y == left);
    CHECK(positionOf(scene, crate).y < 5.0f);
    CHECK(countInLog("lies past MAX_EXTENT") == 1);
}

TEST("a joint whose anchor a step of a tick carries out of the world before its bodies lets them go for the tick's other steps, and is left out and said once") {
    World frame;
    Scene& scene = frame.scene;
    frame.clock.setTickRate(30);
    // Two bodies fall as one, 0.5 m a step, with the joint's anchor 0.1 m inside the edge.
    const float edge     = -Physics::MAX_EXTENT;
    const EntityId lower = addBody(scene, {0.0f, edge + 1.2f, 0.0f}, box(glm::vec3(0.05f)));
    const EntityId upper = addBody(scene, {0.0f, edge + 3.0f, 0.0f}, box(glm::vec3(0.05f)));
    for (const EntityId body : {lower, upper}) bodyOf(scene, body).linearVelocity = {0.0f, -30.0f, 0.0f};
    Joint link;
    link.connected       = upper;
    link.anchor          = {0.0f, -1.1f, 0.0f};
    link.connectedAnchor = {0.0f, -2.9f, 0.0f};
    scene.add(lower, link);

    PhysicsSystem physics;
    frame.tick(physics);
    CHECK_NEAR(positionOf(scene, lower).y, edge + 0.2f, 0.02f);
    CHECK_NEAR(positionOf(scene, upper).y, edge + 2.0f, 0.02f);
    CHECK(countInLog("an anchor or the fixed frame past MAX_EXTENT") == 0);
    frame.tick(physics);
    CHECK(countInLog("an anchor or the fixed frame past MAX_EXTENT") == 1);
}

TEST("a body drawn between ticks past the world's edge stops where the step that carries it out leaves it, as the tick does") {
    World frame;
    Scene& scene = frame.scene;
    frame.clock.setTickRate(Config::MIN_TICK_RATE);
    const float tick = frame.clock.fixedStep();
    const glm::vec3 nearEdge(Physics::MAX_EXTENT - 0.1f, 0.0f, 0.0f);
    const EntityId leaving = addBody(scene, nearEdge, box(glm::vec3(0.05f)));
    bodyOf(scene, leaving).gravityScale   = 0.0f;
    bodyOf(scene, leaving).linearDamping  = 0.0f;
    bodyOf(scene, leaving).linearVelocity = {30.0f, 0.0f, 0.0f};

    // Both are past the first step, which carries it out.
    DrawnAhead ahead;
    ahead.carry(scene, frame.net, 0.5f * tick, tick);
    const glm::vec3 half = positionOf(scene, leaving);
    ahead.putBack(scene);
    ahead.carry(scene, frame.net, tick, tick);
    const glm::vec3 whole = positionOf(scene, leaving);
    ahead.putBack(scene);

    PhysicsSystem physics;
    frame.tick(physics);
    const glm::vec3 ticked = positionOf(scene, leaving);
    CHECK(ticked.x > Physics::MAX_EXTENT);
    CHECK(half == ticked);
    CHECK(whole == ticked);
}

namespace {

constexpr int STACKS = 256;  ///< Enough that each depth's loop is shared with the pool.
constexpr int STAGES = 4;    ///< Bodies in a stack, each under the one before it.

// Where every body is drawn at some moments between two ticks: each stack a body that the step moves, with bodies that their caller moves under it, so each is drawn from where the one above it is.
std::vector<Transform> drawnStacks() {
    World frame;
    Scene& scene     = frame.scene;
    const float tick = frame.clock.fixedStep();
    std::vector<EntityId> bodies;
    for (int s = 0; s < STACKS; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(STACKS);
        EntityId above;
        for (int stage = 0; stage < STAGES; ++stage) {
            const Physics::Motion motion = stage == 0 ? Physics::Motion::Dynamic : Physics::Motion::Kinematic;
            const EntityId id = addBody(scene, {2.0f * t, 1.0f, 0.5f}, box(glm::vec3(0.25f)), motion);
            bodyOf(scene, id).linearVelocity  = {1.0f + t, 2.0f * t, -3.0f};
            bodyOf(scene, id).angularVelocity = {t, 5.0f, 1.0f - t};
            if (above) HierarchyOperations::setParent(scene, id, above);
            above = id;
            bodies.push_back(id);
        }
    }

    DrawnAhead ahead;
    std::vector<Transform> drawn;
    for (const float share : {0.2f, 0.5f, 0.9f}) {
        ahead.carry(scene, frame.net, share * tick, tick);
        for (const EntityId id : bodies) drawn.push_back(scene.get<Transform>(id));
        ahead.putBack(scene);
    }
    return drawn;
}

void checkStacksAtThisPool() {
    std::optional<HeldWorkers> held(std::in_place);
    const std::vector<Transform> alone = drawnStacks();
    held.reset();
    const auto same = [](const Transform& a, const Transform& b) {
        return a.position == b.position && a.rotation == b.rotation;
    };
    // More than once, as what one run's threads do in order another's may not.
    for (int run = 0; run < 8; ++run) {
        const std::vector<Transform> shared = drawnStacks();
        CHECK(std::equal(shared.begin(), shared.end(), alone.begin(), alone.end(), same));
    }
}

} // namespace

TEST("bodies on moving bodies are drawn between ticks in the same places with one worker as with none") {
    Platform::startPool(1);
    checkStacksAtThisPool();
}

TEST("bodies on moving bodies are drawn between ticks in the same places with every worker as with none") {
    Platform::startPool(std::max<size_t>(2, Platform::logicalCpuCount() - 1));
    checkStacksAtThisPool();
}

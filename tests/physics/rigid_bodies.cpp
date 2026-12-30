// Rigid bodies, run through the engine as a game runs them.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_platform/threading/thread_pool.h"

#include "core/clock.h"
#include "core/frame/body_pose.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/physics_settings.h"
#include "io/project/roots.h"
#include "io/project/tick_rate.h"
#include "io/scene/scene_serializer.h"
#include "system/physics/drawn_ahead.h"
#include "system/physics/physics_system.h"
#include "system/physics/push.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/workers.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics  = Vkm::Physics;
namespace Platform = Vkm::Platform;

TEST("a Rigidbody and a Joint start as the step's own do, and a Rigidbody reaches it field by field") {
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
    const Joint joint;
    const Physics::Joint its;
    CHECK(joint.type == its.type);
    CHECK(joint.anchor == its.anchor);
    CHECK(joint.connectedAnchor == its.connectedAnchor);
    CHECK(joint.distance == its.distance);
    CHECK(joint.stiffness == its.stiffness);
    CHECK(joint.holdTorque == its.holdTorque);
    CHECK(joint.holdHertz == its.holdHertz);
    CHECK(joint.collideConnected == its.collideConnected);
    CHECK(joint.resolvedDistance == its.resolvedDistance);
    CHECK(joint.heldRotation == its.heldRotation);
    CHECK(joint.heldResolved == its.heldResolved);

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

TEST("a kinematic body moves as its pose is put, whatever is in its way, and a body put elsewhere goes on from there") {
    World frame;
    Scene& scene = frame.scene;
    addFloor(scene);
    const EntityId pusher = addBody(scene, {-3.0f, 0.5f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Kinematic);
    const EntityId crate  = addCrate(scene, {0.0f, 0.5f, 0.0f});
    const EntityId drifts = addCrate(scene, {0.0f, 20.0f, 0.0f});
    bodyOf(scene, crate).mass            = 50.0f;
    bodyOf(scene, drifts).gravityScale   = 0.0f;
    bodyOf(scene, drifts).linearVelocity = {2.0f, 0.0f, 0.0f};
    PhysicsSystem physics;
    frame.tick(physics);

    // Two meters a second along, and a quarter of a radian a second around.
    const float step = frame.clock.fixedStep();
    for (int tick = 1; tick <= 150; ++tick) {
        const float seconds = static_cast<float>(tick) * step;
        const glm::vec3 at(-3.0f + 2.0f * seconds, 0.5f, 0.0f);
        scene.get<Transform>(pusher).position = at;
        scene.get<Transform>(pusher).rotation = glm::angleAxis(0.25f * seconds, glm::vec3(0.0f, 1.0f, 0.0f));
        frame.tick(physics);
        CHECK_NEAR(positionOf(scene, pusher), at, 1e-5f);
    }
    CHECK_NEAR(bodyOf(scene, pusher).linearVelocity, glm::vec3(2.0f, 0.0f, 0.0f), 1e-4f);
    CHECK_NEAR(bodyOf(scene, pusher).angularVelocity, glm::vec3(0.0f, 0.25f, 0.0f), 1e-4f);
    REQUIRE(positionOf(scene, crate).x > 0.5f);
    REQUIRE(positionOf(scene, drifts).x > 0.5f);

    // A dynamic body has nothing to mark.
    scene.get<Transform>(pusher).position.y = 40.0f;
    Rigidbody::markTeleport(bodyOf(scene, pusher));
    scene.get<Transform>(drifts).position = {0.0f, 30.0f, 0.0f};
    bodyOf(scene, drifts).linearVelocity  = glm::vec3(0.0f);
    for (int tick = 0; tick < 2; ++tick) {
        frame.tick(physics);
        CHECK(bodyOf(scene, pusher).linearVelocity == glm::vec3(0.0f));
        CHECK(bodyOf(scene, pusher).angularVelocity == glm::vec3(0.0f));
        CHECK_NEAR(positionOf(scene, drifts), glm::vec3(0.0f, 30.0f, 0.0f), 1e-6f);
        CHECK(bodyOf(scene, drifts).linearVelocity == glm::vec3(0.0f));
    }
}

TEST("a tick longer than vkmPhysics takes is stepped in equal steps, so a body falls and rides a lift alike at every tick rate") {
    constexpr float RISE = 1.0f;  // In m/s.
    const auto fallenAt = [&](uint32_t tickRate) {
        Game game(tickRate);
        Scene& scene = game.scene();
        const EntityId falls = addCrate(scene, {10.0f, 3.0f, 0.0f});
        const EntityId deck = addBody(scene, glm::vec3(0.0f), box({4.0f, 0.5f, 4.0f}), Physics::Motion::Kinematic);
        const EntityId rider = addCrate(scene, {0.0f, 1.0f, 0.0f});

        // The deck stands for a second and then rises for two, by at most RISE * MAX_DT a step.
        const int second = static_cast<int>(tickRate);
        float fallen     = 0.0f, worst = 0.0f;
        game.run(3 * second, [&](int frame) {
            if (frame == second) fallen = 3.0f - positionOf(scene, falls).y;
            const float deckTop = positionOf(scene, deck).y + 0.5f;
            worst = std::max(worst, std::abs(positionOf(scene, rider).y - 0.5f - deckTop));
            if (frame > second) scene.get<Transform>(deck).position.y += RISE / static_cast<float>(tickRate);
        });
        CHECK(positionOf(scene, deck).y > RISE);
        CHECK(worst <= RISE * Physics::MAX_DT);
        return fallen;
    };

    // In a second, a step puts a body g dt / 2 below free fall, so two tick rates differ by no more than that at MAX_DT.
    const float lag  = 9.81f * Physics::MAX_DT / 2.0f;
    const float at60 = fallenAt(60);
    CHECK(at60 > 9.81f / 2.0f - lag);
    for (const uint32_t tickRate : {50u, 30u, Config::MIN_TICK_RATE}) {
        CHECK(std::abs(fallenAt(tickRate) - at60) <= lag);
    }
    CHECK(countInLog("the physics does not step") == 0);
}

TEST("a dynamic body falls where the scene's gravity points, up to three times the earth's, rests on what is there and sleeps, whatever its scale") {
    for (const glm::vec3& gravity : {PhysicsSettings{}.gravity, glm::vec3(4.0f, 0.0f, 0.0f), glm::vec3(0.0f, -30.0f, 0.0f)}) {
        Game game;
        Scene& scene = game.scene();
        scene.physics().gravity = gravity;
        const glm::vec3 down = glm::normalize(gravity);
        addBody(scene, 20.0f * down, box(glm::vec3(20.0f)), Physics::Motion::Static);
        const EntityId crate = addCrate(scene, -6.0f * down);
        scene.get<Transform>(crate).scale = glm::vec3(3.0f);

        game.run(240, [&](int frame) {
            // Half a second of falling.
            if (frame == 30) CHECK_NEAR(positionOf(scene, crate), -6.0f * down + 0.125f * gravity, 0.05f);
        });

        CHECK_NEAR(positionOf(scene, crate), -0.5f * down, 0.01f);
        CHECK(glm::length(bodyOf(scene, crate).linearVelocity) < 0.01f);
        CHECK(bodyOf(scene, crate).sleeping);
    }
}

TEST("a push at the side of a crate throws it and spins it, under a turned parent too, and throws a character without a spin") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId parent = scene.createEntity();
    Transform turned;
    turned.position = {5.0f, 1.0f, 0.0f};
    turned.rotation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
    scene.add(parent, turned);
    // In the world it stands at x 8.
    const EntityId crate = addCrate(scene, {0.0f, 0.0f, 3.0f});
    HierarchyOperations::setParent(scene, crate, parent);
    push(scene, crate, {0.0f, 0.0f, -2.0f}, {8.5f, 1.0f, 0.0f});
    CHECK_NEAR(bodyOf(scene, crate).linearVelocity, glm::vec3(0.0f, 0.0f, -2.0f), 1e-5f);
    CHECK_NEAR(bodyOf(scene, crate).angularVelocity, glm::vec3(0.0f, 6.0f, 0.0f), 1e-4f);

    const EntityId person = addBody(scene, {0.0f, 0.9f, 0.0f}, capsule(0.3f, 0.6f));
    scene.add(person, CharacterController{});
    push(scene, person, {0.0f, 0.0f, -2.0f}, {0.0f, 1.7f, 0.0f});
    CHECK_NEAR(bodyOf(scene, person).linearVelocity, glm::vec3(0.0f, 0.0f, -2.0f), 1e-5f);
    CHECK(bodyOf(scene, person).angularVelocity == glm::vec3(0.0f));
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

TEST("a body that cannot be stepped is left where it is and said once, and the rest still fall") {
    World frame;
    Scene& scene = frame.scene;
    frame.clock.setTickRate(30);
    addFloor(scene);
    const EntityId broken = addCrate(scene, {3.0f, 4.0f, 0.0f});
    bodyOf(scene, broken).linearVelocity = glm::vec3(std::nanf(""), 0.0f, 0.0f);
    const glm::vec3 lowest(0.0f, -Physics::MAX_EXTENT + 0.1f, 0.0f);
    const EntityId leaves = addBody(scene, lowest, box(glm::vec3(0.05f)));
    bodyOf(scene, leaves).linearVelocity = {0.0f, -30.0f, 0.0f};
    const EntityId crate = addCrate(scene, {0.0f, 4.0f, 0.0f});

    // The first of the tick's two steps carries it out of the world, and it waits out the other.
    PhysicsSystem physics;
    frame.tick(physics);
    const float step = stepParamsOf(scene.physics(), frame.clock.fixedStep()).dt;
    const float left = positionOf(scene, leaves).y;
    CHECK(left < -Physics::MAX_EXTENT);
    CHECK_NEAR(left, lowest.y - 30.0f * step, 0.01f);
    frame.tick(physics, 89);

    CHECK(positionOf(scene, leaves).y == left);
    CHECK(positionOf(scene, broken) == glm::vec3(3.0f, 4.0f, 0.0f));
    CHECK_NEAR(positionOf(scene, crate).y, 0.5f, 0.02f);
    CHECK(countInLog("the physics leaves it out") == 1);
}

TEST("the ball of a new project stays on its floor, however fast the cube turns under it") {
    const std::filesystem::path root = Roots::templates() / "default";
    openTreeProject(root);
    // The project's own code turns the cube, and no test of the engine builds that code.
    for (const float degreesPerSecond : {90.0f, 180.0f, 360.0f, 480.0f, 720.0f}) {
        Game game;
        Scene& scene = game.scene();
        REQUIRE(SceneSerializer::load(scene, game.resources(), (root / Roots::Folder::scenes / "main.json").string()));
        const glm::quat turn = glm::angleAxis(glm::radians(degreesPerSecond / 60.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        Transform& cube = scene.get<Transform>(findNamed(scene, "Spinner"));
        game.run(2 * 60 * 60, [&](int) { cube.rotation = glm::normalize(cube.rotation * turn); });
        CHECK(positionOf(scene, findNamed(scene, "Ball")).y > positionOf(scene, findNamed(scene, "Floor")).y);
    }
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

TEST("a body is drawn between ticks where the tick's steps carry it, by itself or under another, at any tick rate") {
    const int subStepsTried[] = {Physics::MIN_SUB_STEPS, PhysicsSettings::MAX_SUB_STEPS};
    for (const uint32_t rate : {64u, Config::MIN_TICK_RATE}) {
        for (const int subSteps : subStepsTried) {
            World frame;
            Scene& scene = frame.scene;
            frame.clock.setTickRate(rate);
            scene.physics().subSteps = subSteps;
            const float tick = frame.clock.fixedStep();
            const auto worldOf = [&](EntityId id) { return glm::vec3(HierarchyOperations::computeWorldMatrix(scene, id)[3]); };
            addFloor(scene);
            // Kept awake, so that the coast moves it.
            const EntityId resting = addCrate(scene, {0.0f, 0.5f, -10.0f});
            bodyOf(scene, resting).canSleep = false;
            const EntityId falling = addCrate(scene, {30.0f, 20.0f, 0.0f});
            // A platform at 10 m/s, with a part above it that is fixed to it and one that drifts by itself at 3 m/s.
            const EntityId platform = addBody(scene, {0.0f, 0.0f, 50.0f}, box(glm::vec3(0.5f)), Physics::Motion::Kinematic);
            const EntityId fixed    = addBody(scene, {0.0f, 2.0f, 0.0f}, box(glm::vec3(0.25f)), Physics::Motion::Kinematic);
            const EntityId drifting = addBody(scene, {0.0f, 4.0f, 0.0f}, box(glm::vec3(0.25f)));
            for (const EntityId part : {fixed, drifting}) HierarchyOperations::setParent(scene, part, platform);
            bodyOf(scene, drifting).gravityScale   = 0.0f;
            bodyOf(scene, drifting).linearDamping  = 0.0f;
            bodyOf(scene, drifting).linearVelocity = {0.0f, 0.0f, 3.0f};
            PhysicsSystem physics;
            const auto tickOn = [&] {
                scene.get<Transform>(platform).position.x += 10.0f * tick;
                frame.tick(physics);
            };
            for (int t = 0; t < 30; ++t) tickOn();
            CHECK(bodyOf(scene, resting).held);
            CHECK(!bodyOf(scene, falling).held);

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
            const EntityId parent = scene.createEntity();
            Transform turnedAway;
            turnedAway.position = {10.0f, 0.0f, 0.0f};
            turnedAway.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            scene.add(parent, turnedAway);
            const EntityId limb = addBody(scene, glm::vec3(0.0f, 5.0f, 0.0f), box(glm::vec3(0.25f)));
            HierarchyOperations::setParent(scene, limb, parent);
            bodyOf(scene, limb).gravityScale   = 0.0f;
            bodyOf(scene, limb).linearDamping  = 0.0f;
            bodyOf(scene, limb).linearVelocity = {3.0f, 0.0f, 0.0f};

            // Part of the way into the tick. The center of mass has gone straight on. The tolerance is the float rounding of the sub-steps.
            DrawnAhead ahead;
            const float share = 0.4f;
            const float part  = share * tick;
            const glm::vec3 fixedAt = worldOf(fixed), driftingAt = worldOf(drifting);
            ahead.carry(scene, frame.net, part, tick, {});
            const Transform between    = scene.get<Transform>(spun);
            const glm::vec3 fixedDrawn = worldOf(fixed), driftingDrawn = worldOf(drifting);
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
            ahead.carry(scene, frame.net, tick, tick, {});
            const Transform drawn = scene.get<Transform>(spun);
            const glm::vec3 fallingDrawn = positionOf(scene, falling), restingDrawn = positionOf(scene, resting), limbDrawn = worldOf(limb);
            CHECK_NEAR(positionOf(scene, lift), liftAt + glm::vec3(0.0f, 2.0f * tick, 0.0f), 1e-6f);
            CHECK(positionOf(scene, unfit) == glm::vec3(-5.0f, 0.0f, 0.0f));
            ahead.putBack(scene);
            CHECK(positionOf(scene, spun) == glm::vec3(0.0f, 5.0f, 0.0f));
            CHECK(positionOf(scene, limb) == glm::vec3(0.0f, 5.0f, 0.0f));
            // It is not pulled into its floor, where a tick's pull would sink it by half of g tick squared.
            const float sink = 0.5f * glm::length(scene.physics().gravity) * tick * tick;
            CHECK(restingDrawn.y > positionOf(scene, resting).y - 0.5f * sink);

            scene.destroyEntity(unfit);
            tickOn();
            const Transform ticked = scene.get<Transform>(spun);
            CHECK(glm::distance(ticked.position, glm::vec3(0.0f, 5.0f, 0.0f)) > 0.1f);
            CHECK(drawn.position == ticked.position);
            CHECK(drawn.rotation == ticked.rotation);
            CHECK(fallingDrawn == positionOf(scene, falling));
            CHECK(glm::distance(limbDrawn, glm::vec3(10.0f, 5.0f, 0.0f)) > 0.5f * 3.0f * tick);
            CHECK(limbDrawn == worldOf(limb));
            CHECK(glm::distance(fixedAt, worldOf(fixed)) > 0.5f * 10.0f * tick);
            CHECK_NEAR(fixedDrawn, glm::mix(fixedAt, worldOf(fixed), share), 1e-4f);
            CHECK_NEAR(driftingDrawn, glm::mix(driftingAt, worldOf(drifting), share), 1e-4f);
        }
    }
}

TEST("a body under a parent scaled to nearly nothing waits as it is, and moves on once the parent has a size again") {
    for (const glm::vec3& flat : {glm::vec3(1.0f, 0.0f, 1.0f), glm::vec3(0.0f), glm::vec3(1.0f, 1e-4f, 1.0f), glm::vec3(1e-4f)}) {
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
        // Each falls below a thing that shrinks by a tenth a tick, one of them under a small parent. They meet nothing.
        std::vector<EntityId> shrinking, below;
        for (const float above : {1.0f, 0.01f}) {
            const EntityId holder = scene.createEntity();
            Transform small;
            small.scale = glm::vec3(above);
            scene.add(holder, small);
            shrinking.push_back(scene.createEntity());
            scene.add(shrinking.back(), Transform{});
            HierarchyOperations::setParent(scene, shrinking.back(), holder);
            below.push_back(addCrate(scene, {2.0f, 1.0f, 3.0f}));
            HierarchyOperations::setParent(scene, below.back(), shrinking.back());
            bodyOf(scene, below.back()).collidesWith = 0;
        }
        PhysicsSystem physics;
        frame.tick(physics);
        const Transform left  = scene.get<Transform>(crate);
        const glm::vec3 speed = bodyOf(scene, crate).linearVelocity;

        // Joined to a hook below the flat one, and to a body below itself as it is flat too.
        const EntityId hook = scene.createEntity();
        Transform high;
        high.position = {20.0f, 8.0f, 0.0f};
        scene.add(hook, high);
        HierarchyOperations::setParent(scene, hook, top);
        const EntityId load  = addCrate(scene, {20.0f, 7.0f, 0.0f});
        const EntityId car   = addCrate(scene, {0.0f, 5.0f, 20.0f});
        const EntityId wheel = addCrate(scene, {2.0f, 0.0f, 0.0f});
        HierarchyOperations::setParent(scene, wheel, car);
        for (const EntityId id : {load, car, wheel}) bodyOf(scene, id).gravityScale = 0.0f;
        Joint hangs;
        hangs.type      = Physics::JointType::Point;
        hangs.connected = hook;
        hangs.anchor    = {0.0f, 1.0f, 0.0f};
        scene.add(load, hangs);
        Joint axle;
        axle.type            = Physics::JointType::Point;
        axle.connected       = wheel;
        axle.anchor          = {1.0f, 0.0f, 0.0f};
        axle.connectedAnchor = {-1.0f, 0.0f, 0.0f};
        scene.add(car, axle);

        for (const EntityId id : {top, car}) scene.get<Transform>(id).scale = flat;
        DrawnAhead ahead;
        int lost = 0;
        for (int t = 0; t < 400; ++t) {
            for (const EntityId id : shrinking) scene.get<Transform>(id).scale *= 0.9f;
            ahead.carry(scene, frame.net, 0.5f * tick, tick, {});
            CHECK(positionOf(scene, crate) == left.position);
            ahead.putBack(scene);
            frame.tick(physics);
            for (const EntityId id : below) lost += !std::isfinite(glm::length(positionOf(scene, id)));
        }
        CHECK(lost == 0);
        CHECK_NEAR(positionOf(scene, load), glm::vec3(20.0f, 7.0f, 0.0f), 1e-4f);
        CHECK_NEAR(positionOf(scene, car), glm::vec3(0.0f, 5.0f, 20.0f), 1e-4f);
        CHECK(positionOf(scene, crate) == left.position);
        CHECK(scene.get<Transform>(crate).rotation == left.rotation);
        CHECK(bodyOf(scene, crate).linearVelocity == speed);

        scene.get<Transform>(top).scale = glm::vec3(1.0f);
        frame.tick(physics);
        CHECK(bodyOf(scene, crate).linearVelocity.y < speed.y);
        CHECK(positionOf(scene, crate) != left.position);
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
    ahead.carry(scene, frame.net, tick, tick, {});
    const Transform drawn = scene.get<Transform>(crate);
    ahead.putBack(scene);
    frame.tick(physics);
    CHECK(drawn.position == scene.get<Transform>(crate).position);
    CHECK(drawn.rotation == scene.get<Transform>(crate).rotation);
}

TEST("a body that spins under a parent stretched on one axis turns as one without a parent does") {
    World frame;
    Scene& scene = frame.scene;
    Transform stretched;
    stretched.rotation = glm::angleAxis(0.7f, glm::normalize(glm::vec3(1.0f, 2.0f, 0.5f)));
    stretched.scale    = {1.0f, 0.5f, 1.0f};
    const EntityId parent = scene.createEntity();
    scene.add(parent, stretched);
    const EntityId below = addCrate(scene, {0.0f, 1.0f, 3.0f});
    HierarchyOperations::setParent(scene, below, parent);
    const EntityId free = addCrate(scene, {20.0f, 0.0f, 0.0f});
    scene.get<Transform>(free).rotation = stretched.rotation;
    for (const EntityId crate : {below, free}) {
        bodyOf(scene, crate).gravityScale    = 0.0f;
        bodyOf(scene, crate).angularVelocity = {3.0f, 1.0f, -2.0f};
    }

    PhysicsSystem physics;
    for (int t = 0; t < 60; ++t) frame.tick(physics);
    const glm::quat turned = worldPoseOf(scene, below, scene.get<Transform>(below)).rotation;
    CHECK_NEAR(std::fabs(glm::dot(turned, scene.get<Transform>(free).rotation)), 1.0f, 1e-4f);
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
        ahead.carry(scene, frame.net, share * tick, tick, {});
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

TEST("bodies on moving bodies are drawn between ticks in the same places with every worker as with none") {
    Platform::startPool(std::max<size_t>(2, Platform::logicalCpuCount() - 1));
    checkStacksAtThisPool();
}

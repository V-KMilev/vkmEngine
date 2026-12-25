// An entity put somewhere else at once.

#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_physics/tolerance.h"

#include "base/math/rotation.h"
#include "base/reflect/reflect.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "system/physics/teleport.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

Transform poseAt(const glm::vec3& position, float yaw = 0.0f) {
    Transform to;
    to.position = position;
    to.rotation = Math::fromYawPitch(yaw, 0.0f);
    return to;
}

glm::mat4 worldOf(const Scene& scene, EntityId id) {
    return HierarchyOperations::computeWorldMatrix(scene, id);
}

} // namespace

TEST("a teleport puts an entity at a pose in the world whatever its parent, and all below it goes along, every body of it at rest") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId parent = scene.createEntity();
    Transform turned = poseAt({5.0f, 1.0f, 0.0f}, glm::half_pi<float>());
    turned.scale = glm::vec3(2.0f);
    scene.add(parent, turned);
    const EntityId cart  = addCrate(scene, {1.0f, 0.0f, 0.0f});
    const EntityId wheel = addCrate(scene, {0.0f, 0.0f, 1.0f});
    HierarchyOperations::setParent(scene, cart, parent);
    HierarchyOperations::setParent(scene, wheel, cart);
    for (const EntityId part : {cart, wheel}) {
        bodyOf(scene, part).linearVelocity  = {3.0f, 0.0f, 0.0f};
        bodyOf(scene, part).angularVelocity = {0.0f, 4.0f, 0.0f};
    }
    const glm::mat4 wheelInCart = glm::inverse(worldOf(scene, cart)) * worldOf(scene, wheel);

    const Transform to = poseAt({-7.0f, 3.0f, 2.0f}, 1.0f);
    teleport(scene, cart, to);

    const glm::mat4 cartWorld = worldOf(scene, cart);
    CHECK_NEAR(glm::vec3(cartWorld[3]), to.position, 1e-5f);
    CHECK_NEAR(std::fabs(glm::dot(Math::worldRotationOf(cartWorld), to.rotation)), 1.0f, 1e-6f);
    CHECK_NEAR(glm::length(glm::vec3(cartWorld[0])), 2.0f, 1e-5f);
    const glm::vec3 wheelAt(worldOf(scene, wheel)[3]);
    CHECK_NEAR(wheelAt, glm::vec3((cartWorld * wheelInCart)[3]), 1e-5f);
    for (const EntityId part : {cart, wheel}) {
        CHECK(bodyOf(scene, part).linearVelocity == glm::vec3(0.0f));
        CHECK(bodyOf(scene, part).angularVelocity == glm::vec3(0.0f));
    }
}

    World frame;
    Scene& scene = frame.scene;
    const EntityId parent = scene.createEntity();
TEST("a teleport under a parent scaled to zero or nearly so counts once the parent has its size again") {
    for (const float least : {0.0f, 1e-4f}) {
        World frame;
        Scene& scene = frame.scene;
        const EntityId parent = scene.createEntity();
        Transform none = poseAt({5.0f, 1.0f, 0.0f}, glm::half_pi<float>());
        none.scale = glm::vec3(least);
        scene.add(parent, none);
        const EntityId cart = addCrate(scene, {1.0f, 0.0f, 0.0f});
        HierarchyOperations::setParent(scene, cart, parent);

        const Transform to = poseAt({-7.0f, 3.0f, 2.0f}, 1.0f);
        teleport(scene, cart, to);
        scene.get<Transform>(parent).scale = glm::vec3(1.0f);

        const glm::mat4 cartWorld = worldOf(scene, cart);
        CHECK_NEAR(glm::vec3(cartWorld[3]), to.position, 1e-5f);
        CHECK_NEAR(std::fabs(glm::dot(Math::worldRotationOf(cartWorld), to.rotation)), 1.0f, 1e-6f);
    }
}

TEST("a body asleep on the ground falls from where a teleport puts it, also against a wall") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId crate = addCrate(scene, {0.0f, 0.5f, 0.0f});
    const float up = 3.0f;
    // A contact would keep a body asleep there.
    const glm::vec3 half(0.5f, up + 1.0f, 2.0f);
    addBody(scene, {1.0f - Physics::MAX_SINK, half.y, 0.0f}, box(half), Physics::Motion::Static);
    bool slept = false;
    game.run(240, [&](int frame) {
        if (frame != 180) return;
        slept = bodyOf(scene, crate).sleeping;
        teleport(scene, crate, poseAt({0.0f, up, 0.0f}));
    });

    REQUIRE(slept);
    CHECK_NEAR(positionOf(scene, crate).y, 0.5f, 0.05f);
}

TEST("a teleport leaves a character its settings, its stance and the way it is asked to go, and forgets the rest of its walk") {
    World frame;
    Scene& scene = frame.scene;
    const EntityId id = addBody(scene, {0.0f, 0.9f, 0.0f}, capsule(0.3f, 0.6f));
    scene.add(id, CharacterController{});
    CharacterController& walk = scene.get<CharacterController>(id);
    walk.jumpSpeed          = 8.0f;
    walk.moveInput          = {1.0f, 0.0f, 2.0f};
    walk.wantedStance       = Stance::Prone;
    walk.stance             = Stance::Crouched;
    walk.standingHalfHeight = 0.6f;
    const CharacterController kept = walk;

    walk.grounded       = true;
    walk.slideRequested = true;
    walk.stepVelocity   = {3.0f, 0.0f, 0.0f};
    walk.coastVelocity  = {3.0f, 0.0f, 0.0f};
    teleport(scene, id, poseAt({6.0f, 0.9f, -6.0f}));

    CHECK(Reflect::same(walk, kept));
    CHECK(walk.moveInput == kept.moveInput);
    CHECK(walk.wantedStance == kept.wantedStance);
    CHECK(walk.stance == kept.stance);
    CHECK(walk.standingHalfHeight == kept.standingHalfHeight);
    CHECK(!walk.grounded);
    CHECK(!walk.slideRequested);
    CHECK(walk.stepVelocity == glm::vec3(0.0f));
    CHECK(walk.coastVelocity == glm::vec3(0.0f));
}

TEST("a character teleported off a shove, with a jump asked for, stands still where it was put") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // No behavior, which would clear the jump in the next tick.
    const EntityId id = addBody(scene, {0.0f, 0.9f, 0.0f}, capsule(0.3f, 0.6f));
    scene.add(id, CharacterController{});
    CharacterController& walk = scene.get<CharacterController>(id);
    walk.canBeShoved = true;
    const glm::vec3 there(6.0f, 0.9f, -6.0f);
    bool shoved    = false;
    float farthest = 0.0f;
    game.run(120, [&](int frame) {
        if (frame == 30) bodyOf(scene, id).linearVelocity = {9.0f, 0.0f, 0.0f};
        if (frame == 34) {
            shoved             = walk.coasting();
            walk.jumpRequested = true;
            teleport(scene, id, poseAt(there));
        }
        if (frame > 34) farthest = glm::max(farthest, glm::distance(positionOf(scene, id), there));
    });

    REQUIRE(shoved);
    CHECK(farthest <= 2.0f * Physics::MAX_SINK);
    CHECK(walk.grounded);
}

// An entity put somewhere else at once.

#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_physics/tolerance.h"

#include "base/event/event_bus.h"
#include "base/math/rotation.h"
#include "base/reflect/reflect.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "system/physics/physics_events.h"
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

TEST("a thing teleported in its sleep, off a shove or out of a fall goes on from there at rest") {
    constexpr int WHEN = 184;
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const auto addCharacter = [&](const glm::vec3& at) {
        const EntityId id = addBody(scene, at, capsule(0.3f, 0.6f));
        scene.add(id, CharacterController{});
        return id;
    };
    // It goes up against a wall, where a contact would keep a body asleep.
    const EntityId crate = addCrate(scene, {0.0f, 0.5f, 0.0f});
    addBody(scene, {1.0f - Physics::MAX_SINK, 4.0f, 0.0f}, box({0.5f, 4.0f, 2.0f}), Physics::Motion::Static);
    // No behavior, which would clear the jump in the next tick.
    const EntityId shoved = addCharacter({0.0f, 0.9f, -10.0f});
    const EntityId falls  = addCharacter({-10.0f, 60.0f, 0.0f});
    const glm::vec3 there(6.0f, 0.9f, -6.0f);
    CharacterController& walk = scene.get<CharacterController>(shoved);
    CharacterController& fall = scene.get<CharacterController>(falls);
    walk.canBeShoved  = true;
    fall.jumpSpeed    = 8.0f;
    fall.moveInput    = {1.0f, 0.0f, 2.0f};
    fall.wantedStance = Stance::Crouched;
    int landings = 0;
    game.events().subscribe<LandingEvent>([&](const LandingEvent&) { ++landings; });

    float farthest = 0.0f;
    game.run(260, [&](int frame) {
        if (frame == WHEN - 4) bodyOf(scene, shoved).linearVelocity = {9.0f, 0.0f, 0.0f};
        if (frame > WHEN) farthest = glm::max(farthest, glm::distance(positionOf(scene, shoved), there));
        if (frame != WHEN) return;
        const CharacterController asked = fall;
        REQUIRE(bodyOf(scene, crate).sleeping);
        REQUIRE(walk.coasting());
        REQUIRE(asked.airborne);
        REQUIRE(asked.stance == Stance::Crouched);
        walk.jumpRequested  = true;
        walk.slideRequested = true;
        teleport(scene, crate, poseAt({0.0f, 3.0f, 0.0f}));
        teleport(scene, shoved, poseAt(there));
        teleport(scene, falls, poseAt({-6.0f, 0.9f, 6.0f}));
        CHECK(!walk.slideRequested);
        CHECK(Reflect::same(fall, asked));
        CHECK(fall.moveInput == asked.moveInput);
        CHECK(fall.wantedStance == asked.wantedStance);
        CHECK(fall.stance == asked.stance);
        CHECK(fall.standingHalfHeight == asked.standingHalfHeight);
    });

    CHECK_NEAR(positionOf(scene, crate).y, 0.5f, 0.05f);
    CHECK(farthest <= 2.0f * Physics::MAX_SINK);
    CHECK(walk.grounded);
    CHECK(fall.grounded);
    CHECK(landings == 0);
}

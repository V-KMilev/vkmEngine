// What joints hold, and how a chain hangs.

#include <algorithm>
#include <vector>

#include "ecs/component/physics/joint.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/physics_settings.h"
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

EntityId addPoint(Scene& scene, const glm::vec3& at) {
    const EntityId id = scene.createEntity();
    Transform transform;
    transform.position = at;
    scene.add(id, transform);
    return id;
}

Joint& joinTo(
    Scene& scene,
    EntityId body,
    EntityId other,
    Physics::JointType type,
    const glm::vec3& anchor,
    const glm::vec3& otherAnchor = glm::vec3(0.0f)
) {
    Joint joint;
    joint.type            = type;
    joint.connected       = other;
    joint.anchor          = anchor;
    joint.connectedAnchor = otherAnchor;
    return scene.add(body, joint);
}

} // namespace

TEST("a Joint starts as the step's Joint does") {
    const Joint authored;
    const Physics::Joint library;
    CHECK(authored.type == library.type);
    CHECK(authored.anchor == library.anchor);
    CHECK(authored.connectedAnchor == library.connectedAnchor);
    CHECK(authored.distance == library.distance);
    CHECK(authored.stiffness == library.stiffness);
    CHECK(authored.holdTorque == library.holdTorque);
    CHECK(authored.holdHertz == library.holdHertz);
    CHECK(authored.collideConnected == library.collideConnected);
    CHECK(authored.resolvedDistance == library.resolvedDistance);
    CHECK(authored.heldRotation == library.heldRotation);
    CHECK(authored.heldResolved == library.heldResolved);
}

TEST("a distance joint with no length takes the first tick's, written back as its resolvedDistance, its own -1 kept") {
    Game game;
    Scene& scene     = game.scene();
    const EntityId a = addCrate(scene, {0.0f, 0.0f, 0.0f});
    const EntityId b = addCrate(scene, {3.0f, 0.0f, 0.0f});
    for (const EntityId id : {a, b}) bodyOf(scene, id).gravityScale = 0.0f;
    joinTo(scene, a, b, Physics::JointType::Distance, glm::vec3(0.0f)).distance = -1.0f;
    bodyOf(scene, b).linearVelocity = {4.0f, 0.0f, 0.0f};

    game.run(60);

    CHECK_NEAR(scene.get<Joint>(a).resolvedDistance, 3.0f, 1e-4f);
    CHECK(scene.get<Joint>(a).distance == -1.0f);
}

TEST("a chain hangs at its length") {
    Game game;
    Scene& scene   = game.scene();
    EntityId above = addPoint(scene, {0.0f, 10.0f, 0.0f});
    std::vector<EntityId> links;
    for (int i = 0; i < 8; ++i) {
        const EntityId link = addBody(scene, {0.0f, 9.75f - i * 0.5f, 0.0f}, box({0.1f, 0.25f, 0.1f}));
        bodyOf(scene, link).mass = 2.0f;
        joinTo(
            scene,
            link,
            above,
            Physics::JointType::Point,
            {0.0f, 0.25f, 0.0f},
            i == 0 ? glm::vec3(0.0f) : glm::vec3(0.0f, -0.25f, 0.0f)
        );
        links.push_back(link);
        above = link;
    }
    const EntityId lamp = addBody(scene, {0.0f, 5.75f, 0.0f}, box(glm::vec3(0.25f)));
    bodyOf(scene, lamp).mass = 20.0f;
    joinTo(scene, lamp, links.back(), Physics::JointType::Point, {0.0f, 0.25f, 0.0f}, {0.0f, -0.25f, 0.0f});

    game.run(240);

    // Eight links of half a meter and half of the lamp: its center hangs 4.25 m below the hook, and the chain may stretch by 2%.
    CHECK_NEAR(positionOf(scene, lamp).y, 5.75f, 0.085f);
    CHECK(bodyOf(scene, lamp).sleeping);
}

TEST("a joint's hold brings the angle back as fast as its holdHertz says, so a stiffer hold sags less under a load") {
    // The most that a meter-long arm, held level at one end, sags below it.
    const auto sag = [](float hertz) {
        Game game;
        Scene& scene = game.scene();
        const EntityId wall = addPoint(scene, {0.0f, 5.0f, 0.0f});
        const EntityId arm  = addBody(scene, {0.5f, 5.0f, 0.0f}, box({0.5f, 0.05f, 0.05f}));
        Joint& joint = joinTo(scene, arm, wall, Physics::JointType::Point, {-0.5f, 0.0f, 0.0f});
        joint.holdTorque = 1000.0f;
        joint.holdHertz  = hertz;
        float most = 0.0f;
        game.run(120, [&](int) { most = std::max(most, 5.0f - positionOf(scene, arm).y); });
        return most;
    };
    CHECK(sag(2.0f) > 4.0f * sag(30.0f));
}
TEST("a joint keeps its place while what holds its other end is scaled to zero or nearly so, a hook's parent or the body itself with the other below it") {
    for (const float least : {0.0f, 1e-4f}) {
        World frame;
        Scene& scene = frame.scene;
        scene.physics().gravity = glm::vec3(0.0f);
        const EntityId crane = addPoint(scene, {20.0f, 0.0f, 0.0f});
        const EntityId hook  = addPoint(scene, {0.0f, 8.0f, 0.0f});
        HierarchyOperations::setParent(scene, hook, crane);
        const EntityId load = addCrate(scene, {20.0f, 7.0f, 0.0f});
        joinTo(scene, load, hook, Physics::JointType::Point, {0.0f, 1.0f, 0.0f});

        const EntityId car   = addCrate(scene, {0.0f, 5.0f, 0.0f});
        const EntityId wheel = addCrate(scene, {2.0f, 0.0f, 0.0f});
        HierarchyOperations::setParent(scene, wheel, car);
        joinTo(scene, car, wheel, Physics::JointType::Point, {1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f});

        for (const EntityId flat : {crane, car}) scene.get<Transform>(flat).scale = glm::vec3(least);
        PhysicsSystem physics;
        frame.tick(physics, 30);
        CHECK_NEAR(positionOf(scene, load), glm::vec3(20.0f, 7.0f, 0.0f), 1e-4f);
        CHECK_NEAR(positionOf(scene, car), glm::vec3(0.0f, 5.0f, 0.0f), 1e-4f);
    }
}

TEST("a joint naming no body, or itself, holds nothing, and one naming itself is said once") {
    Game game;
    Scene& scene = game.scene();
    const EntityId loose = addCrate(scene, {0.0f, 10.0f, 0.0f});
    joinTo(scene, loose, EntityId{}, Physics::JointType::Point, glm::vec3(0.0f));
    const EntityId self = addCrate(scene, {3.0f, 10.0f, 0.0f});
    joinTo(scene, self, self, Physics::JointType::Point, glm::vec3(0.0f));

    game.run(60);

    CHECK(positionOf(scene, loose).y < 6.0f);
    CHECK(positionOf(scene, self).y < 6.0f);
    CHECK(countInLog("its own entity") == 1);
}

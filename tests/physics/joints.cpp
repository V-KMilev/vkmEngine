// What joints hold, and how a chain hangs.

#include <vector>

#include "ecs/component/physics/joint.h"
#include "ecs/scene.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"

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

TEST("joints hold a chain at its length, take the one they begin with when given none, and hold nothing alone") {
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

    // Two that drift apart, joined by a distance that nobody gave.
    const EntityId tows  = addCrate(scene, {0.0f, 0.0f, 20.0f});
    const EntityId towed = addCrate(scene, {3.0f, 0.0f, 20.0f});
    for (const EntityId id : {tows, towed}) bodyOf(scene, id).gravityScale = 0.0f;
    joinTo(scene, tows, towed, Physics::JointType::Distance, glm::vec3(0.0f)).distance = -1.0f;
    bodyOf(scene, towed).linearVelocity = {4.0f, 0.0f, 0.0f};

    const EntityId loose = addCrate(scene, {-10.0f, 10.0f, 0.0f});
    const EntityId self  = addCrate(scene, {10.0f, 10.0f, 0.0f});
    joinTo(scene, loose, EntityId{}, Physics::JointType::Point, glm::vec3(0.0f));
    joinTo(scene, self, self, Physics::JointType::Point, glm::vec3(0.0f));

    game.run(240);

    // Eight links of half a meter and half of the lamp: its center hangs 4.25 m below the hook, and the chain may stretch by 2%.
    CHECK_NEAR(positionOf(scene, lamp).y, 5.75f, 0.085f);
    CHECK(bodyOf(scene, lamp).sleeping);
    // Its own -1 is kept, or a scene saved here would hold them where they are.
    CHECK_NEAR(scene.get<Joint>(tows).resolvedDistance, 3.0f, 1e-4f);
    CHECK(scene.get<Joint>(tows).distance == -1.0f);
    for (const EntityId id : {loose, self}) CHECK(positionOf(scene, id).y < 6.0f);
    CHECK(countInLog("its own entity") == 1);
}

// The view that a tick steers by: the camera as the last frame showed it.

#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/axes.h"
#include "base/math/rotation.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/game.h"

namespace CameraViewTests {

using namespace Vkm::Engine;

class ViewKeeper : public Behavior<ViewKeeper> {
    public:
        void onFixedUpdate(float) override { views.push_back(command().view); }

    public:
        std::vector<glm::quat> views;
};

} // namespace CameraViewTests

VKM_BEHAVIOR(::CameraViewTests::ViewKeeper)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using CameraViewTests::ViewKeeper;

namespace {

bool looksAlong(const glm::quat& a, const glm::quat& b) {
    return glm::dot(Math::computeForward(a), Math::computeForward(b)) > 0.9999f;
}

} // namespace

TEST("a headless game poses its camera every frame: a turn written after one frame is shown by the next and steers the tick after it") {
    Game game;
    Scene& scene = game.scene();
    // The marker is a child of the camera, so this reads the camera's matrix too.
    const EntityId body = scene.createEntity();
    scene.add(body, Transform{});
    const EntityId eye = scene.createEntity();
    Transform eyeHeight;
    eyeHeight.position = {0.0f, 1.6f, 0.0f};
    scene.add(eye, eyeHeight);
    HierarchyOperations::setParent(scene, eye, body);
    const EntityId camera = scene.createEntity();
    scene.add(camera, Transform{});
    scene.add(camera, Camera{});
    FollowCamera firstPerson;
    firstPerson.target   = eye;
    firstPerson.distance = 0.0f;
    firstPerson.height   = 0.0f;
    scene.add(camera, firstPerson);
    const EntityId marker = scene.createEntity();
    scene.add(marker, Transform{});
    HierarchyOperations::setParent(scene, marker, camera);
    const ViewKeeper& keeping = addBehavior<ViewKeeper>(scene, body);

    const glm::quat turned = Math::fromYawPitch(glm::radians(60.0f), glm::radians(-10.0f));
    glm::quat shown{1.0f, 0.0f, 0.0f, 0.0f};
    game.run(3, [&](int frame) {
        if (frame == 1) scene.get<Transform>(camera).rotation = turned;
        if (frame == 2) shown = Math::worldRotationOf(scene.get<WorldTransform>(camera).model);
    });

    CHECK(looksAlong(shown, turned));
    REQUIRE(keeping.views.size() == 3u);
    CHECK(!looksAlong(keeping.views[1], turned));
    CHECK(looksAlong(keeping.views[2], turned));
}

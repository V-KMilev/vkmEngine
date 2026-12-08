// A camera that follows a character.

#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/rotation.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/transform.h"
#include "input/input_binding.h"
#include "system/camera/follow_camera_system.h"
#include "vkm_platform/input/key.h"
#include "vkm_platform/window/window.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;
namespace Physics = Vkm::Physics;

namespace {

constexpr float DISTANCE = 5.0f;
constexpr float HEIGHT   = 1.0f;

// An aspect of its own, so that no viewport decides its near plane.
Camera lens() {
    Camera camera;
    camera.aspect = 16.0f / 9.0f;
    return camera;
}

EntityId addTarget(Scene& scene, const glm::vec3& at = glm::vec3(0.0f)) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    scene.add(id, pose);
    return id;
}

EntityId addFollower(Scene& scene, EntityId target) {
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    scene.add(id, lens());
    FollowCamera follow;
    follow.target     = target;
    follow.distance   = DISTANCE;
    follow.height     = HEIGHT;
    follow.lookAction = "Look";
    scene.add(id, follow);
    return id;
}

void runFrame(World& world, FollowCameraSystem& system) {
    world.input.update(world.device, false, false);
    world.clock.requestStep(1);
    world.clock.beginFrame();
    while (world.clock.consumeFixedStep()) {}
    system.update(world.ctx);
    world.device.endFrame();
}

glm::vec2 yawPitchOf(const glm::quat& rotation) {
    glm::vec2 angles(0.0f);
    Math::toYawPitch(Math::computeForward(rotation), angles.x, angles.y);
    return angles;
}

} // namespace

TEST("a follow camera stands behind its target, a wall between them pulls it in short of the wall, and once clear it eases back out") {
    Game game;
    Scene& scene = game.scene();
    const EntityId eye = addFollower(scene, addTarget(scene));
    // Its near face is 3 m behind the pivot.
    const ColliderPart panel = box({5.0f, 5.0f, 0.1f});
    const EntityId wall = addBody(scene, {0.0f, HEIGHT, 3.1f}, panel, Physics::Motion::Static);
    const float reach = Camera::nearPlaneRadius(lens(), 0.0f);

    std::vector<glm::vec3> at;
    game.run(130, [&](int frame) {
        at.push_back(scene.get<Transform>(eye).position);
        if (frame == 10) scene.get<Collider>(wall).enabled = false;
    });

    // Its near plane is just short of the wall.
    CHECK_NEAR(at[0], glm::vec3(0.0f, HEIGHT, 3.0f - reach), 1e-3f);
    CHECK_NEAR(at[9], at[0], 1e-6f);
    CHECK(at[10].z < 3.0f);
    bool easing = true;
    for (size_t i = 10; i < at.size(); ++i) easing = easing && at[i].z >= at[i - 1].z && at[i].z <= DISTANCE;
    CHECK(easing);
    CHECK_NEAR(at.back(), glm::vec3(0.0f, HEIGHT, DISTANCE), 0.01f);
    // It was never turned.
    CHECK(scene.get<Transform>(eye).rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
}

TEST("a follow camera turns with the pointer while its look action is held or the cursor is a look control, within its pitch limits, and follows its target the frame it moves") {
    World world;
    world.input.setActions({{"Look", {InputBinding::mouse(MouseButton::Right)}}});
    const EntityId target = addTarget(world.scene);
    const EntityId eye    = addFollower(world.scene, target);
    const FollowCamera& follow = world.scene.get<FollowCamera>(eye);
    FollowCameraSystem system;
    world.clock.setPaused(true);

    // 100 pixels to the right in each frame: without the look action, with it, with it and far up, and without it but with the cursor disabled.
    std::vector<glm::vec2> turned;
    const auto moveAndRun = [&](float up) {
        world.device.moveTo(world.device.x() + 100.0, world.device.y() - static_cast<double>(up));
        runFrame(world, system);
        turned.push_back(yawPitchOf(world.scene.get<Transform>(eye).rotation));
    };
    moveAndRun(0.0f);
    world.device.setButton(MouseButton::Right, true);
    moveAndRun(0.0f);
    moveAndRun(1.0e5f);
    world.device.setButton(MouseButton::Right, false);
    world.cursor.game = CursorMode::Disabled;
    moveAndRun(0.0f);

    const float step = 100.0f * follow.sensitivity;
    CHECK_NEAR(turned[0], glm::vec2(0.0f), 1e-6f);
    CHECK_NEAR(turned[1], glm::vec2(-step, 0.0f), 1e-5f);
    CHECK_NEAR(turned[2], glm::vec2(-2.0f * step, follow.maxPitch), 1e-5f);
    CHECK_NEAR(turned[3], glm::vec2(-3.0f * step, follow.maxPitch), 1e-5f);

    world.scene.get<Transform>(target).position = {3.0f, 0.0f, -2.0f};
    runFrame(world, system);
    const Transform& pose = world.scene.get<Transform>(eye);
    const glm::vec3  pivot(3.0f, HEIGHT, -2.0f);
    CHECK_NEAR(pose.position, pivot - Math::computeForward(pose.rotation) * DISTANCE, 1e-4f);
}

TEST("a follow camera stays where it is while the world stands still, and with no target") {
    World world;
    const EntityId target   = addTarget(world.scene, {0.0f, 0.0f, -10.0f});
    const EntityId follower = addFollower(world.scene, target);
    const EntityId alone    = addFollower(world.scene, EntityId{});
    FollowCameraSystem system;
    world.clock.setPaused(true);

    world.clock.beginFrame();
    system.update(world.ctx);
    CHECK(world.scene.get<Transform>(follower).position == glm::vec3(0.0f));

    runFrame(world, system);
    const glm::vec3 behind(0.0f, HEIGHT, DISTANCE - 10.0f);
    CHECK_NEAR(world.scene.get<Transform>(follower).position, behind, 1e-5f);
    CHECK(world.scene.get<Transform>(alone).position == glm::vec3(0.0f));
}

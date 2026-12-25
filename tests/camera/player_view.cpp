// The player's view: the field of view the player chose, on a camera that takes it, and their mouse sensitivity and inverted look, on the camera that follows them.

#include <optional>

#include <glm/glm.hpp>

#include "base/math/rotation.h"
#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "system/camera/follow_camera_system.h"
#include "vkm_platform/input/input_state.h"
#include "vkm_platform/window/window.h"

#include "harness/check.h"
#include "harness/player.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

EntityId addFollower(Scene& scene) {
    const EntityId target = scene.createEntity();
    scene.add(target, Transform{});
    const EntityId eye = scene.createEntity();
    scene.add(eye, Transform{});
    Camera lens;
    lens.aspect = 16.0f / 9.0f;
    scene.add(eye, lens);
    FollowCamera follow;
    follow.target = target;
    scene.add(eye, follow);
    return eye;
}

glm::vec2 yawPitchOf(const glm::quat& rotation) {
    glm::vec2 angles(0.0f);
    Math::toYawPitch(Math::computeForward(rotation), angles.x, angles.y);
    return angles;
}

float yawOf(const glm::quat& rotation) { return yawPitchOf(rotation).x; }

// One frame in which the pointer moves by @p by, in window pixels, after one in which it stands still.
void turnBy(World& world, FollowCameraSystem& system, const glm::dvec2& by) {
    world.input.update(world.device, false, false);
    world.device.endFrame();
    world.device.moveTo(world.device.x() + by.x, world.device.y() + by.y);
    world.input.update(world.device, false, false);
    world.clock.requestStep(1);
    world.clock.beginFrame();
    while (world.clock.consumeFixedStep()) {}
    system.update(world);
    world.device.endFrame();
}

} // namespace

TEST("a camera that takes the player's field of view draws at it once they chose one, one that does not at its own, either narrowed by its zoom") {
    Camera lens;
    const std::optional<float> chosen = glm::radians(90.0f);
    CHECK(!lens.takesPlayerFov);
    CHECK(Camera::fieldOfView(lens, chosen) == lens.fovY);

    lens.takesPlayerFov = true;
    CHECK(Camera::fieldOfView(lens, std::nullopt) == lens.fovY);
    CHECK_NEAR(Camera::fieldOfView(lens, chosen), glm::radians(90.0f), 1e-6f);

    // Aiming.
    lens.zoom = 0.75f;
    CHECK_NEAR(Camera::fieldOfView(lens, chosen), glm::radians(67.5f), 1e-5f);
    lens.takesPlayerFov = false;
    CHECK_NEAR(Camera::fieldOfView(lens, chosen), lens.fovY * 0.75f, 1e-6f);
    // Held to what a camera takes.
    lens.zoom = 0.01f;
    CHECK(Camera::fieldOfView(lens, chosen) == Camera::MIN_FOV_Y);
}

TEST("a follow camera turns at its own speed times the player's mouse sensitivity and its camera's zoom") {
    World world;
    const EntityId eye   = addFollower(world.scene);
    FollowCamera& follow = world.scene.get<FollowCamera>(eye);
    world.scene.get<Camera>(eye).zoom = 0.5f;
    choose(world.player, [](PlayerSettings& chosen) { chosen.mouseSensitivity = 3.0f; });
    world.cursor.game = CursorMode::Disabled;
    FollowCameraSystem system;
    world.clock.setPaused(true);

    world.device.moveTo(100.0, 0.0);
    world.input.update(world.device, false, false);
    world.device.endFrame();
    world.device.moveTo(200.0, 0.0);
    world.input.update(world.device, false, false);
    world.clock.requestStep(1);
    world.clock.beginFrame();
    while (world.clock.consumeFixedStep()) {}
    system.update(world);

    const float turned = 100.0f * follow.sensitivity * 3.0f * 0.5f;
    CHECK_NEAR(yawOf(world.scene.get<Transform>(eye).rotation), -turned, 1e-5f);
}

TEST("a follow camera the player inverts turns down as the mouse moves up, and sideways as before") {
    World world;
    const EntityId eye = addFollower(world.scene);
    const FollowCamera& follow = world.scene.get<FollowCamera>(eye);
    const glm::quat& rotation = world.scene.get<Transform>(eye).rotation;
    world.cursor.game = CursorMode::Disabled;
    FollowCameraSystem system;
    world.clock.setPaused(true);
    world.device.moveTo(500.0, 500.0);

    // Up the screen is less y. Small enough to stay inside the pitch limits.
    const glm::dvec2 rightAndUp(10.0, -10.0);
    const float step     = 10.0f * follow.sensitivity;
    const glm::vec2 from = yawPitchOf(rotation);
    turnBy(world, system, rightAndUp);
    const glm::vec2 upright = yawPitchOf(rotation);
    CHECK_NEAR(upright - from, glm::vec2(-step, step), 1e-5f);

    choose(world.player, [](PlayerSettings& chosen) { chosen.invertY = true; });
    turnBy(world, system, rightAndUp);
    CHECK_NEAR(yawPitchOf(rotation) - upright, glm::vec2(-step, -step), 1e-5f);
}

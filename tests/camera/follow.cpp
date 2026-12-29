// A camera that follows a character.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/rotation.h"
#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/input_map.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/physics_settings.h"
#include "input/input_binding.h"
#include "system/camera/follow_camera_system.h"
#include "system/physics/teleport.h"
#include "vkm_platform/input/input_state.h"
#include "vkm_platform/input/key.h"
#include "vkm_platform/window/window.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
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
    system.update(world);
    world.device.endFrame();
}

// A body and the eye it carries, which a camera follows.
struct Rider {
    EntityId body;
    EntityId eye;
};

Rider addRider(Scene& scene, const glm::vec3& at = glm::vec3(0.0f)) {
    Rider rider{addBody(scene, at, capsule(0.3f, 0.6f)), addTarget(scene)};
    HierarchyOperations::setParent(scene, rider.eye, rider.body);
    return rider;
}

// A character that runs along X and looks out of its own eyes.
struct Runner {
    EntityId body;
    EntityId camera;
};

Runner addRunner(Scene& scene, const glm::vec3& feet, float run) {
    const Rider rider = addRider(scene, feet + glm::vec3(0.0f, 0.9f, 0.0f));
    CharacterController walk;
    walk.moveInput = {run, 0.0f, 0.0f};
    scene.add(rider.body, walk);
    const Runner runner{rider.body, addFollower(scene, rider.eye)};
    scene.get<FollowCamera>(runner.camera).distance = 0.0f;
    scene.get<FollowCamera>(runner.camera).height   = 0.0f;
    return runner;
}

// How far its view is off its eyes.
glm::vec3 glideOf(Scene& scene, const Runner& runner) {
    return scene.get<Transform>(runner.camera).position - positionOf(scene, runner.body);
}

Transform facing(const glm::vec3& position, float yaw) {
    Transform to;
    to.position = position;
    to.rotation = Math::fromYawPitch(yaw, 0.0f);
    return to;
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
    const float reach = Camera::nearPlaneRadius(lens(), 0.0f, std::nullopt);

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
    // From rest: its second step out is longer than its first.
    CHECK(at[10].z - at[9].z < at[11].z - at[10].z);
    CHECK_NEAR(at.back(), glm::vec3(0.0f, HEIGHT, DISTANCE), 0.01f);
    // It was never turned.
    CHECK(scene.get<Transform>(eye).rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
}

TEST("a follow camera that a wall pushes onto its character is too near to show it, and one that stands back or looks out of its eyes is not") {
    Game game;
    Scene& scene = game.scene();
    const auto follow = [&](const glm::vec3& feet, float distance) {
        const Runner runner = addRunner(scene, feet, 0.0f);
        scene.get<FollowCamera>(runner.camera).distance = distance;
        return runner.camera;
    };
    // The character is 0.6 m wide. This wall leaves 0.5 m behind its middle, and goes at frame 10.
    const EntityId pushed = follow({0.0f, 0.0f, 0.0f}, DISTANCE);
    const EntityId wall   = addBody(scene, {0.0f, 1.0f, 0.6f}, box({2.0f, 2.0f, 0.1f}), Physics::Motion::Static);
    const EntityId free   = follow({50.0f, 0.0f, 0.0f}, DISTANCE);
    const EntityId eyes   = follow({100.0f, 0.0f, 0.0f}, 0.0f);
    addBody(scene, {50.0f, -0.5f, 0.0f}, box({100.0f, 0.5f, 10.0f}), Physics::Motion::Static);

    std::vector<bool> tooNear;
    game.run(130, [&](int frame) {
        tooNear.push_back(scene.get<FollowCamera>(pushed).tooNear);
        if (frame == 10) scene.get<Collider>(wall).enabled = false;
    });
    CHECK(tooNear[9]);
    CHECK(!tooNear.back());
    CHECK(std::is_sorted(tooNear.begin(), tooNear.end(), std::greater<bool>()));
    CHECK(!scene.get<FollowCamera>(free).tooNear);
    CHECK(!scene.get<FollowCamera>(eyes).tooNear);
}

TEST("a follow camera ignores what crosses its view, and is pulled in by what stays there or its own turn would cross") {
    Game game;
    Scene& scene = game.scene();
    const EntityId eye = addFollower(scene, addTarget(scene));
    const EntityId post = addBody(scene, {0.0f, HEIGHT, DISTANCE * 0.5f}, box({0.1f, 2.0f, 0.1f}), Physics::Motion::Static);
    scene.get<Collider>(post).enabled = false;
    // A quarter turn swings this one through the wall along its left.
    const EntityId turning = addFollower(scene, addTarget(scene, {50.0f, 0.0f, 0.0f}));
    addBody(scene, {48.0f, HEIGHT, DISTANCE * 0.5f}, box({0.1f, 3.0f, DISTANCE}), Physics::Motion::Static);
    const int hold = static_cast<int>(FollowCameraSystem::HOLD_TIME / game.clock().fixedStep());

    // Across the view for half the hold from frame 10, and for good from frame 40.
    std::vector<float> back;
    std::vector<glm::vec3> turned;
    game.run(40 + 2 * hold, [&](int frame) {
        back.push_back(scene.get<Transform>(eye).position.z);
        turned.push_back(scene.get<Transform>(turning).position);
        if (frame == 10 || frame == 40) scene.get<Collider>(post).enabled = true;
        if (frame == 10 + hold / 2) scene.get<Collider>(post).enabled = false;
        if (frame == 10) scene.get<Transform>(turning).rotation = glm::angleAxis(glm::radians(-90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    });

    bool held = true;
    for (int i = 0; i < 40 + hold; ++i) held = held && back[static_cast<size_t>(i)] == DISTANCE;
    CHECK(held);
    CHECK(back[static_cast<size_t>(41 + hold)] < DISTANCE * 0.5f);
    // Short of the wall in the frame it turned in.
    CHECK_NEAR(turned[9], glm::vec3(50.0f, HEIGHT, DISTANCE), 1e-4f);
    CHECK(turned[10].x > 48.1f);
    CHECK(turned[10].x < 50.0f);
}

TEST("a follow camera with a glide moves from where it stands to its place behind its target over the glide, from rest, as it starts following") {
    Game game;
    Scene& scene = game.scene();
    const EntityId eye = addFollower(scene, addTarget(scene));
    const glm::vec3 menu(10.0f, 8.0f, -6.0f);
    scene.get<Transform>(eye).position = menu;
    FollowCamera& follow = scene.get<FollowCamera>(eye);
    follow.glide = 0.5f;
    const float tick = game.clock().fixedStep();

    std::vector<glm::vec3> at;
    std::vector<float> elapsed;
    float clock = 0.0f;
    game.run(static_cast<int>(2.0f * follow.glide / tick), [&](int) {
        clock += game.clock().deltaTime();
        at.push_back(scene.get<Transform>(eye).position);
        elapsed.push_back(clock);
    });

    // From rest: its first step is shorter than an even glide's.
    const glm::vec3 behind(0.0f, HEIGHT, DISTANCE);
    const float way = glm::distance(menu, behind);
    size_t first    = 0;
    while (first < at.size() && glm::distance(at[first], menu) == 0.0f) ++first;
    REQUIRE(first < at.size());
    CHECK(glm::distance(at[first], menu) < way * tick / follow.glide);
    // Each frame nearer, and there as the glide's time runs out, counted from the first frame, which takes over.
    size_t there = 0;
    bool nearing = true;
    for (size_t i = 1; i < at.size(); ++i) {
        nearing = nearing && glm::distance(at[i], behind) <= glm::distance(at[i - 1], behind);
        if (there == 0 && glm::distance(at[i], behind) <= 1e-5f) there = i;
    }
    CHECK(nearing);
    REQUIRE(there > 0);
    CHECK_NEAR(elapsed[there], follow.glide, 0.5f * tick);
    CHECK_NEAR(at.back(), behind, 1e-6f);
    CHECK(scene.get<Transform>(eye).rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
}

TEST("a follow camera whose glide would cross a wall glides up to it and then stands behind its target, and one that starts inside something stands there at once") {
    const glm::vec3 start(0.0f, HEIGHT, 3.0f * DISTANCE);
    const glm::vec3 behind(0.0f, HEIGHT, DISTANCE);
    const auto addGlider = [&](Scene& scene) {
        const EntityId eye = addFollower(scene, addTarget(scene));
        scene.get<Transform>(eye).position = start;
        scene.get<FollowCamera>(eye).glide = 0.5f;
        return eye;
    };

    Game game;
    Scene& scene = game.scene();
    const EntityId eye = addGlider(scene);
    // Its far face is halfway along the glide.
    const float face = 2.0f * DISTANCE + 0.1f;
    addBody(scene, {0.0f, HEIGHT, 2.0f * DISTANCE}, box({5.0f, 5.0f, 0.1f}), Physics::Motion::Static);
    std::vector<glm::vec3> at;
    game.run(40, [&](int) { at.push_back(scene.get<Transform>(eye).position); });

    size_t cut = 0;
    while (cut < at.size() && glm::distance(at[cut], behind) > 1e-5f) ++cut;
    REQUIRE(cut > 0);
    REQUIRE(cut < at.size());
    CHECK(at[cut - 1].z < start.z);
    bool shortOf = true;
    for (size_t i = 0; i < cut; ++i) shortOf = shortOf && at[i].z > face;
    CHECK(shortOf);
    bool stays = true;
    for (size_t i = cut; i < at.size(); ++i) stays = stays && glm::distance(at[i], behind) <= 1e-5f;
    CHECK(stays);

    Game boxed;
    Scene& inside = boxed.scene();
    const EntityId shut = addGlider(inside);
    addBody(inside, start, box({1.0f, 1.0f, 1.0f}), Physics::Motion::Static);
    boxed.run(1);
    CHECK_NEAR(inside.get<Transform>(shut).position, behind, 1e-5f);
}

TEST("a follow camera turns with the pointer while it may look, and moves with its target unless the world stands still") {
    World world;
    world.input.setActions({{"Look", {InputBinding::mouse(MouseButton::Right)}}});
    const EntityId target = addTarget(world.scene);
    const EntityId eye    = addFollower(world.scene, target);
    FollowCamera& follow  = world.scene.get<FollowCamera>(eye);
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

    const glm::vec3 stood = pose.position;
    world.scene.get<Transform>(target).position = glm::vec3(0.0f);
    world.clock.beginFrame();
    system.update(world);
    CHECK(pose.position == stood);
    follow.target = EntityId{};
    runFrame(world, system);
    CHECK(pose.position == stood);
}

TEST("a follow camera stands behind a teleported target in that frame, and looks the way the target was put to face, once") {
    World world;
    Scene& scene = world.scene;
    const Rider rider = addRider(scene);
    const EntityId eye = addFollower(scene, rider.eye);
    addBody(scene, {0.0f, HEIGHT, 2.0f}, box({5.0f, 5.0f, 0.1f}), Physics::Motion::Static);
    FollowCameraSystem system;
    world.clock.setPaused(true);
    runFrame(world, system);
    REQUIRE(scene.get<Transform>(eye).position.z < 2.0f);
    const auto lookOf = [&](EntityId camera) { return yawPitchOf(scene.get<Transform>(camera).rotation); };

    const float yaw    = 2.0f;
    const Transform to = facing({40.0f, 0.0f, 0.0f}, yaw);
    teleport(scene, rider.body, to);
    runFrame(world, system);
    const glm::vec3 up(0.0f, HEIGHT, 0.0f);
    const glm::vec3 behind = to.position + up - Math::computeForward(to.rotation) * DISTANCE;
    CHECK_NEAR(scene.get<Transform>(eye).position, behind, 1e-4f);
    CHECK_NEAR(lookOf(eye), glm::vec2(yaw, 0.0f), 1e-5f);

    // The game turns the view and the body on, and two more cameras begin: one on that body, and one on a body that was never put.
    const glm::vec2 on(yaw + 0.5f, 0.0f);
    const glm::quat turned = Math::fromYawPitch(on.x, on.y);
    const EntityId late    = addFollower(scene, rider.eye);
    const EntityId other   = addFollower(scene, addRider(scene, {0.0f, 0.0f, -20.0f}).eye);
    for (const EntityId id : {eye, rider.body, late, other}) scene.get<Transform>(id).rotation = turned;
    runFrame(world, system);
    CHECK_NEAR(lookOf(eye), on, 1e-5f);
    CHECK_NEAR(lookOf(late), glm::vec2(yaw, 0.0f), 1e-5f);
    CHECK_NEAR(scene.get<Transform>(late).position, behind, 1e-4f);
    CHECK(scene.get<Transform>(other).rotation == turned);

    // A prediction that the server takes back turns nothing, nor does a teleport whose facing the game cleared.
    --bodyOf(scene, rider.body).teleports;
    runFrame(world, system);
    CHECK_NEAR(lookOf(eye), on, 1e-5f);
    const glm::vec3 there(-40.0f, 0.0f, 0.0f);
    teleport(scene, rider.body, facing(there, yaw));
    bodyOf(scene, rider.body).teleportFacing.reset();
    runFrame(world, system);
    CHECK_NEAR(lookOf(eye), on, 1e-5f);
    CHECK_NEAR(scene.get<Transform>(eye).position, there + up - Math::computeForward(turned) * DISTANCE, 1e-4f);
}

TEST("a follow camera keeps its look when it is given another body in place of its own, and when it comes back to a body that nothing has put since, and when its own is destroyed looks as the next was put, but for the one it followed before") {
    World world;
    Scene& scene = world.scene;
    const glm::vec3 there(10.0f, 0.0f, 0.0f);
    const Rider first  = addRider(scene);
    const Rider second = addRider(scene, there);
    const EntityId eye = addFollower(scene, first.eye);
    FollowCameraSystem system;
    world.clock.setPaused(true);
    runFrame(world, system);
    const auto lookOn = [&](EntityId target) {
        scene.get<FollowCamera>(eye).target = target;
        runFrame(world, system);
        return yawPitchOf(scene.get<Transform>(eye).rotation);
    };

    teleport(scene, second.body, facing(there, 1.0f));
    CHECK_NEAR(lookOn(second.eye), glm::vec2(0.0f), 1e-6f);
    CHECK_NEAR(lookOn(EntityId{}), glm::vec2(0.0f), 1e-6f);
    CHECK_NEAR(lookOn(second.eye), glm::vec2(0.0f), 1e-6f);
    // Put while the camera follows nothing, it turns the camera that comes back to it.
    lookOn(EntityId{});
    teleport(scene, second.body, facing(there, 2.0f));
    CHECK_NEAR(lookOn(second.eye), glm::vec2(2.0f, 0.0f), 1e-5f);
    // A driver whose vehicle is destroyed was put long ago.
    lookOn(first.eye);
    scene.get<Transform>(eye).rotation = Math::fromYawPitch(1.5f, 0.0f);
    lookOn(first.eye);
    scene.destroyEntity(first.body);
    CHECK_NEAR(lookOn(second.eye), glm::vec2(1.5f, 0.0f), 1e-5f);
    // At a respawn the one that it follows is destroyed as the next one is put.
    const Rider third = addRider(scene);
    teleport(scene, third.body, facing({0.0f, 0.0f, 0.0f}, 3.0f));
    scene.destroyEntity(second.body);
    CHECK_NEAR(lookOn(third.eye), glm::vec2(3.0f, 0.0f), 1e-5f);
}

TEST("a follow camera glides over what a character's feet meet: a low edge, a curb up and down, and a landing") {
    struct Course {
        float rise;  // Of a block across the way.
        float drop;  // How high over the floor it starts.
    };
    for (const Course course : {Course{0.05f, 0.0f}, Course{0.15f, 0.0f}, Course{0.35f, 0.0f}, Course{0.0f, 1.0f}}) {
        Game game;
        Scene& scene     = game.scene();
        const float tick = game.clock().fixedStep();
        addFloor(scene);
        if (course.rise > 0.0f) addBody(scene, {3.0f, course.rise / 2.0f, 0.0f}, box({1.0f, course.rise / 2.0f, 2.0f}), Physics::Motion::Static);
        const Runner runner = addRunner(scene, {0.0f, course.drop, 0.0f}, 5.5f);

        std::vector<float> eye, body;
        glm::vec3 due(0.0f);
        float apart = 0.0f;
        game.run(120, [&](int frame) {
            const glm::vec3 at = scene.get<Transform>(runner.camera).position;
            eye.push_back(at.y);
            body.push_back(positionOf(scene, runner.body).y);
            // A frame drawn as this tick came would have stood here.
            if (frame > 1) apart = std::max(apart, glm::distance(at, due));
            const CharacterController& cc = scene.get<CharacterController>(runner.body);
            due = cc.glide.headedTo.value_or(at) + cc.glideAfter(tick).gap;
        });

        // How much its speed upward changes in a tick, at most, and that of the body it looks from.
        const auto roughest = [&](const std::vector<float>& y) {
            float most = 0.0f;
            for (size_t k = 2; k < y.size(); ++k) most = std::max(most, std::fabs(y[k] - 2.0f * y[k - 1] + y[k - 2]) / tick);
            return most;
        };
        // A landing stops the eye as it stops the body, and lets it down no harder.
        CHECK(roughest(eye) < (course.rise > 0.0f ? 0.5f : 1.0f) * roughest(body));
        CHECK_NEAR(eye.back(), body.back(), 1e-3f);
        // What held it up as a tick began may end within it, and it falls for the rest.
        CHECK(apart < glm::length(scene.physics().gravity) * tick * tick);
    }
}

TEST("a follow camera goes at once with a jump, a bump or a teleport, and sinks no deeper than a step on a landing") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const Runner jumps  = addRunner(scene, {-10.0f, 0.0f, 0.0f}, 5.5f);
    const Runner bumps  = addRunner(scene, {-10.0f, 0.0f, 5.0f}, 5.5f);
    const Runner stops  = addRunner(scene, {-10.0f, 0.0f, 10.0f}, 5.5f);
    const Runner leaves = addRunner(scene, {-10.0f, 0.0f, 15.0f}, 5.5f);
    // As fast as after a fall of 100 m.
    const Runner lands = addRunner(scene, {-10.0f, 3.0f, -5.0f}, 0.0f);
    bodyOf(scene, lands.body).linearVelocity.y = -44.0f;
    // 40 cm over its head, where a jump rises over a meter.
    addBody(scene, {0.0f, 2.45f, 5.0f}, box({15.0f, 0.25f, 1.0f}), Physics::Motion::Static);
    addBody(scene, {-5.0f, 1.0f, 10.0f}, box({0.5f, 1.0f, 1.0f}), Physics::Motion::Static);

    float jumping = 0.0f, over = 0.0f, into = 0.0f, left = 0.0f, highest = 0.0f, deepest = 0.0f;
    game.run(90, [&](int frame) {
        if (frame == 30) {
            for (const Runner& runner : {jumps, bumps}) scene.get<CharacterController>(runner.body).jumpRequested = true;
        }
        // From ground to ground, where its feet would glide over whatever moved them.
        if (frame == 60) teleport(scene, leaves.body, facing({10.0f, positionOf(scene, leaves.body).y, 15.0f}, 0.0f));
        const auto inTheAir = [&](const Runner& runner) { return !scene.get<CharacterController>(runner.body).grounded; };
        if (frame > 30 && inTheAir(jumps)) jumping = std::max(jumping, glm::length(glideOf(scene, jumps)));
        if (frame > 30 && inTheAir(bumps)) over = std::max(over, glideOf(scene, bumps).y);
        highest = std::max(highest, positionOf(scene, bumps.body).y);
        into    = std::max(into, glideOf(scene, stops).x);
        if (frame > 60) left = std::max(left, glm::length(glideOf(scene, leaves)));
        // At any time between two ticks.
        for (const float part : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
            deepest = std::max(deepest, -scene.get<CharacterController>(lands.body).glideAfter(part * game.clock().fixedStep()).gap.y);
        }
    });

    // Under the ceiling, and no farther into it than a tick of the jump.
    CHECK(highest < 1.3f + scene.get<CharacterController>(bumps.body).jumpSpeed * game.clock().fixedStep());
    CHECK_NEAR(positionOf(scene, stops.body).x, -5.8f, 0.02f);
    CHECK(jumping < 1e-3f);
    CHECK(over < 1e-3f);
    CHECK(into < 1e-3f);
    CHECK(left < 1e-3f);
    CHECK(scene.get<CharacterController>(lands.body).grounded);
    CHECK_NEAR(deepest, scene.get<CharacterController>(lands.body).stepHeight, 1e-3f);
}

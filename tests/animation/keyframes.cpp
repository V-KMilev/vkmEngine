// An Animation's tracks drive its entity's Transform on the tick.

#include <cmath>
#include <map>
#include <string>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <nlohmann/json.hpp>

#include "base/math/easing.h"
#include "base/reflect/enum_names.h"
#include "core/clock.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/json/json_file.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_mapping.h"
#include "io/scene/scene_serializer.h"
#include "net/net_session.h"
#include "resource/resource_manager.h"
#include "system/animation/animation_system.h"
#include "system/physics/drawn_ahead.h"
#include "system/physics/physics_system.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

Animation slide(const glm::vec3& from, const glm::vec3& to, bool looping) {
    Animation animation;
    animation.position.addKeyframe(0.0f, from);
    animation.position.addKeyframe(1.0f, to);
    animation.looping = looping;
    return animation;
}

EntityId addAnimated(Scene& scene, const Animation& animation, const glm::vec3& scale = glm::vec3(1.0f)) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.scale = scale;
    scene.add(id, pose);
    scene.add(id, animation);
    return id;
}

glm::vec3 at(Game& game, EntityId id) { return game.scene().get<Transform>(id).position; }

// A world with what moves an animated thing in it, tick by tick and in the frames between.
struct Stage {
    World           world;
    Scene&          scene = world.scene;
    AnimationSystem animations;
    PhysicsSystem   physics;
    DrawnAhead      drawnAhead;

    float step() { return world.clock.fixedStep(); }

    void tick(int ticks = 1) {
        for (int t = 0; t < ticks; ++t) {
            world.tick(animations);
            world.tick(physics);
        }
    }

    // Calls look as a frame that is drawn ahead seconds after the last tick.
    template<typename Look>
    void frame(float ahead, Look && look) {
        std::vector<DrawnPose> animated;
        AnimationSystem::gatherDrawnPoses(scene, world.net, ahead, animated);
        drawnAhead.carry(scene, world.net, ahead, step(), animated);
        look();
        drawnAhead.putBack(scene);
    }
};

glm::vec3 worldPositionOf(const Scene& scene, EntityId id) {
    return glm::vec3(HierarchyOperations::computeWorldMatrix(scene, id)[3]);
}

bool sameBits(const Transform& a, const Transform& b) {
    return a.position == b.position && a.rotation == b.rotation && a.scale == b.scale;
}

} // namespace

TEST("a keyframe track moves its entity through its keys, looped or played once, at its speed") {
    Game game;
    Scene& scene = game.scene();
    Animation turning = slide({0.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f}, true);
    turning.rotation.addKeyframe(0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    turning.rotation.addKeyframe(1.0f, glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
    const EntityId looped = addAnimated(scene, turning, glm::vec3(2.0f));
    const EntityId once   = addAnimated(scene, slide({0.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f}, false));
    Animation fast = slide({0.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f}, true);
    fast.speed = 2.0f;
    const EntityId doubled = addAnimated(scene, fast);

    game.run(20);
    const glm::quat thirdTurn = glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    CHECK_NEAR(at(game, looped), glm::vec3(2.0f, 0.0f, 0.0f), 1e-3f);
    CHECK_NEAR(nearerSign(scene.get<Transform>(looped).rotation, thirdTurn), thirdTurn, 1e-3f);
    CHECK(scene.get<Transform>(looped).scale == glm::vec3(2.0f));
    CHECK_NEAR(at(game, once), glm::vec3(2.0f, 0.0f, 0.0f), 1e-3f);
    CHECK_NEAR(at(game, doubled).x, 4.0f, 1e-3f);

    // A second and a quarter in, the loop is a quarter into its second lap, and the one at double speed halfway through its third.
    Game later;
    const EntityId loopedLater = addAnimated(later.scene(), turning);
    const EntityId onceLater   = addAnimated(
        later.scene(),
        slide({0.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f}, false)
    );
    const EntityId fastLater = addAnimated(later.scene(), fast);
    later.run(75);
    CHECK_NEAR(at(later, loopedLater).x, 1.5f, 1e-3f);
    CHECK_NEAR(at(later, onceLater).x, 6.0f, 1e-5f);
    CHECK(!later.scene().get<Animation>(onceLater).playing);
    CHECK(later.scene().get<Animation>(loopedLater).playing);
    CHECK_NEAR(at(later, fastLater).x, 3.0f, 1e-3f);
}

TEST("every easing curve runs from its first key to its last and bends the way its name says") {
    std::vector<AnimationTrack<float>> tracks;
    std::map<std::string, size_t> byName;
    for (uint8_t e = 0; e < static_cast<uint8_t>(Math::Easing::Count); ++e) {
        AnimationTrack<float> track;
        track.easing = static_cast<Math::Easing>(e);
        track.addKeyframe(0.0f, 0.0f);
        track.addKeyframe(1.0f, 1.0f);
        tracks.push_back(track);
        byName[Reflect::enumName(static_cast<Math::Easing>(e))] = e;
    }
    for (uint8_t e = 0; e < static_cast<uint8_t>(Math::Easing::Count); ++e) {
        const std::string name = Reflect::enumName(static_cast<Math::Easing>(e));
        const AnimationTrack<float>& track = tracks[e];
        CHECK(track.valueAt(0.0f) == 0.0f);
        CHECK(track.valueAt(1.0f) == 1.0f);
        const bool inOut = name.rfind("easeInOut", 0) == 0;
        if (name == "linear") {
            CHECK_NEAR(track.valueAt(0.3f), 0.3f, 1e-6f);
        } else if (inOut) {
            CHECK_NEAR(track.valueAt(0.5f), 0.5f, 1e-5f);
            CHECK(track.valueAt(0.25f) < 0.25f);
            for (const float t : {0.1f, 0.3f, 0.45f}) CHECK_NEAR(
                track.valueAt(1.0f - t),
                1.0f - track.valueAt(t),
                1e-4f
            );
        } else if (name.rfind("easeIn", 0) == 0) {
            CHECK(track.valueAt(0.25f) < 0.25f);
        } else {
            REQUIRE(name.rfind("easeOut", 0) == 0);
            CHECK(track.valueAt(0.75f) > 0.75f);
            // An EaseOut curve is its EaseIn played backward.
            REQUIRE(byName.count("easeIn" + name.substr(7)) == 1);
            const AnimationTrack<float>& in = tracks[byName["easeIn" + name.substr(7)]];
            for (const float t : {0.1f, 0.4f, 0.8f}) CHECK_NEAR(
                track.valueAt(t),
                1.0f - in.valueAt(1.0f - t),
                1e-4f
            );
        }
    }
}

TEST("a clip on a kinematic body carries what stands on it, and leaves it still when the clip ends") {
    Game game;
    Scene& scene = game.scene();
    const EntityId deck = addBody(scene, {0.0f, 1.0f, 0.0f}, box({2.0f, 0.25f, 2.0f}), Physics::Motion::Kinematic);
    // At most 1.9 m/s^2, so friction keeps the crate on the deck.
    Animation ferry;
    ferry.position.easing = Math::Easing::EaseInOutSine;
    ferry.position.addKeyframe(0.0f, {0.0f, 1.0f, 0.0f});
    ferry.position.addKeyframe(4.0f, {6.0f, 1.0f, 0.0f});
    ferry.looping = false;
    scene.add(deck, ferry);
    const EntityId crate = addCrate(scene, {0.0f, 1.75f, 0.0f});

    glm::vec3 deckSpeed(0.0f);
    game.run(300, [&](int frame) {
        if (frame == 120) deckSpeed = scene.get<Rigidbody>(deck).linearVelocity;
    });

    // Halfway, the clip moves at 3 pi / 4 m/s.
    CHECK_NEAR(deckSpeed, glm::vec3(2.3562f, 0.0f, 0.0f), 0.01f);
    CHECK(scene.get<Rigidbody>(deck).linearVelocity == glm::vec3(0.0f));
    CHECK_NEAR(at(game, deck), glm::vec3(6.0f, 1.0f, 0.0f), 1e-4f);
    CHECK_NEAR(at(game, crate).x, 6.0f, 0.05f);
    CHECK_NEAR(at(game, crate).y, 1.75f, 0.02f);
    CHECK(glm::length(scene.get<Rigidbody>(crate).linearVelocity) < 0.05f);
}

TEST("a body on a clip that ends where it began keeps its speed as the clip starts again, and one on a loop that jumps back has none in that tick, nor has a body below it") {
    Game game;
    Scene& scene = game.scene();
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const EntityId deck = addBody(scene, {0.0f, 1.0f, 0.0f}, box({2.0f, 0.25f, 2.0f}), Physics::Motion::Kinematic);
    Animation spin;
    for (int quarter = 0; quarter <= 4; ++quarter) {
        const float at = 0.25f * static_cast<float>(quarter);
        spin.rotation.addKeyframe(at, glm::angleAxis(at * glm::two_pi<float>(), up));
    }
    scene.add(deck, spin);

    const EntityId belt = addBody(scene, {0.0f, 1.0f, 9.0f}, box(glm::vec3(0.5f)), Physics::Motion::Kinematic);
    scene.add(belt, slide({0.0f, 1.0f, 9.0f}, {6.0f, 1.0f, 9.0f}, true));
    const EntityId rider = addBody(scene, {0.0f, 2.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Kinematic);
    HierarchyOperations::setParent(scene, rider, belt);

    int jumps = 0;
    uint8_t deckMarks = 0;
    float beltAt = 0.0f;
    // The belt goes back four times. The deck makes three laps, plays on to its end, and is then played again.
    game.run(251, [&](int frame) {
        const Rigidbody& turning = scene.get<Rigidbody>(deck);
        Animation& clip = scene.get<Animation>(deck);
        if (frame == 2) deckMarks = turning.teleports;
        if (frame == 190) clip.looping = false;
        if (frame == 250) {
            CHECK(!clip.playing);
            clip.playing = true;
        }
        const bool back = at(game, belt).x < beltAt;
        beltAt = at(game, belt).x;
        if (frame < 3) return;

        if (frame <= 190 || frame == 251) CHECK_NEAR(turning.angularVelocity, glm::two_pi<float>() * up, 0.01f);
        jumps += back;
        for (const EntityId id : {belt, rider}) {
            CHECK_NEAR(scene.get<Rigidbody>(id).linearVelocity.x, back ? 0.0f : 6.0f, 0.01f);
        }
    });
    CHECK(jumps == 4);
    CHECK(scene.get<Rigidbody>(deck).teleports == deckMarks);
}

TEST("a finished one-shot does not start again, and a saved scene plays it again from the start") {
    Game game;
    const EntityId shot = addAnimated(game.scene(), slide({0.0f, 0.0f, 0.0f}, {4.0f, 0.0f, 0.0f}, false));
    game.run(150);
    CHECK_NEAR(at(game, shot).x, 4.0f, 1e-5f);
    CHECK(!game.scene().get<Animation>(shot).playing);

    // A save does not hold how far a clip has played.
    const std::string saved = SceneSerializer::saveToString(game.scene(), game.resources());
    Game again;
    REQUIRE(SceneSerializer::loadFromString(saved, again.scene(), again.resources()));
    EntityId loaded;
    again.scene().forEach<Animation>([&](EntityId id, Animation&) { loaded = id; });
    REQUIRE(loaded);
    const Animation& fresh = again.scene().get<Animation>(loaded);
    CHECK(fresh.playOnStart);
    CHECK(!fresh.playing);
    CHECK(fresh.time == 0.0f);
    again.run(30);
    CHECK_NEAR(at(again, loaded).x, 2.0f, 1e-3f);
}

TEST("a key set at a key's own time takes its place, and one set any other time, however near, is a key of its own") {
    AnimationTrack<float> track;
    for (const float at : {1.5f, 5000.0f}) {
        track.setKeyframe(at, 1.0f);
        track.setKeyframe(at, 2.0f);
        track.setKeyframe(std::nextafter(at, 2.0f * at), 3.0f);
    }
    REQUIRE(track.keyframes.size() == 4);
    CHECK(track.keyframes[0].v == 2.0f);
    CHECK(track.keyframes[1].v == 3.0f);
    CHECK(track.keyframes[2].v == 2.0f);
    CHECK(track.keyframes[3].v == 3.0f);
}

TEST("a track is written as its easing and its keys, and a file's keys out of order are read in time order") {
    Animation bob;
    bob.position.easing = Math::Easing::EaseInOutSine;
    bob.position.addKeyframe(2.0f, {0.0f, 5.0f, 0.0f});
    bob.position.addKeyframe(0.0f, {0.0f, 0.0f, 0.0f});

    const ResourceManager noAssets;
    auto noEntity = [](EntityId) { return 0u; };
    const EntityNamer name(noEntity);
    const nlohmann::json saved = ComponentSerializer::save(bob, ComponentSerializer::Namer{noAssets, name});
    CHECK(saved["position"]["easing"] == "easeInOutSine");
    CHECK(saved["position"]["keyframes"] == parseJson(R"([{"t": 0.0, "v": [0, 0, 0]}, {"t": 2.0, "v": [0, 5, 0]}])"));

    // The keys are out of order on purpose.
    const nlohmann::json file = parseJson(R"({"scale": {"keyframes": [{"t": 3, "v": [3, 3, 3]}, {"t": 1, "v": [1, 1, 1]}, {"t": 2, "v": [2, 2, 2]}]}})");
    ResourceManager resources;
    auto noSlot = [](uint32_t) { return EntityId{}; };
    const EntityResolver resolve(noSlot);
    Animation read;
    ComponentSerializer::load(file, read, ComponentSerializer::Resolver{resources, resolve});
    REQUIRE(read.scale.keyframes.size() == 3u);
    for (size_t k = 0; k < 3; ++k) CHECK(read.scale.keyframes[k].t == static_cast<float>(k + 1));
    CHECK_NEAR(read.scale.valueAt(1.5f), glm::vec3(1.5f), 1e-5f);
}

TEST("what an Animation moves is drawn where it is at the moment of each frame, its size too, with a body or without, and put back after it") {
    Stage stage;
    Scene& scene = stage.scene;
    // A meter a second, a radian a second, and one size more a second.
    Animation moving;
    moving.position.addKeyframe(0.0f, {0.0f, 0.0f, 0.0f});
    moving.position.addKeyframe(4.0f, {4.0f, 0.0f, 0.0f});
    moving.rotation.addKeyframe(0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    moving.rotation.addKeyframe(2.0f, glm::angleAxis(2.0f, glm::vec3(0.0f, 1.0f, 0.0f)));
    moving.scale.addKeyframe(0.0f, glm::vec3(1.0f));
    moving.scale.addKeyframe(4.0f, glm::vec3(5.0f));
    const EntityId prop   = addAnimated(scene, moving);
    const EntityId sensor = addBody(scene, glm::vec3(0.0f), box(glm::vec3(0.25f)), Physics::Motion::Static);
    const EntityId lift   = addBody(scene, glm::vec3(0.0f), box(glm::vec3(0.25f)), Physics::Motion::Kinematic);
    for (const EntityId body : {sensor, lift}) scene.add(body, moving);

    stage.tick(2);
    int ticks = 2;
    for (int f = 6; f < 144; ++f) {
        const float now = static_cast<float>(f) / 144.0f;
        for (; static_cast<float>(ticks + 1) * stage.step() <= now; ++ticks) stage.tick();
        const float ahead = now - static_cast<float>(ticks) * stage.step();
        for (const EntityId id : {prop, sensor, lift}) {
            const Transform left = scene.get<Transform>(id);
            stage.frame(ahead, [&] {
                const Transform& drawn = scene.get<Transform>(id);
                CHECK_NEAR(drawn.position.x, now, 1e-4f);
                CHECK_NEAR(glm::angle(drawn.rotation), now, 1e-3f);
                CHECK_NEAR(drawn.scale.y, 1.0f + now, 1e-4f);
            });
            CHECK(sameBits(scene.get<Transform>(id), left));
        }
    }
}

TEST("what hangs below a thing that an Animation moves is drawn moving with it once, with a kinematic body or without") {
    Stage stage;
    Scene& scene = stage.scene;
    Animation turning = slide({0.0f, 0.0f, 0.0f}, {8.0f, 0.0f, 0.0f}, true);
    turning.rotation.addKeyframe(0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    turning.rotation.addKeyframe(1.0f, glm::angleAxis(1.0f, glm::vec3(0.0f, 1.0f, 0.0f)));
    const EntityId wheel = addAnimated(scene, turning);
    const EntityId bare  = scene.createEntity();
    scene.add(bare, Transform{{0.0f, 0.0f, 2.0f}});
    const EntityId solid = addBody(scene, {0.0f, 0.0f, 2.0f}, box(glm::vec3(0.25f)), Physics::Motion::Kinematic);
    for (const EntityId part : {bare, solid}) HierarchyOperations::setParent(scene, part, wheel);

    stage.tick(5);
    const glm::vec3 from = worldPositionOf(scene, bare);
    glm::vec3 halfway(0.0f);
    stage.frame(0.5f * stage.step(), [&] {
        halfway = worldPositionOf(scene, bare);
        CHECK_NEAR(worldPositionOf(scene, solid), halfway, 1e-3f);
    });
    stage.tick();
    CHECK(glm::distance(from, halfway) > 0.05f);
    CHECK_NEAR(halfway, 0.5f * (from + worldPositionOf(scene, bare)), 1e-3f);
}

TEST("a loop that jumps back is drawn at its end until the tick, and one that ends where it began goes on") {
    for (const float speed : {1.0f, -1.0f}) {
        Stage stage;
        Scene& scene = stage.scene;
        Animation jumping = slide({0.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f}, true);
        jumping.speed = speed;
        Animation circling = jumping;
        circling.position.setKeyframe(0.5f, {3.0f, 0.0f, 0.0f});
        circling.position.setKeyframe(1.0f, {0.0f, 0.0f, 0.0f});
        // After a tick, the loop ends in the middle of the next.
        jumping.time  = speed > 0.0f ? 1.0f - 1.5f * stage.step() : 1.5f * stage.step();
        circling.time = jumping.time;
        const EntityId jumps   = addAnimated(scene, jumping);
        const EntityId circles = addAnimated(scene, circling);
        stage.tick();

        const float end = speed > 0.0f ? 6.0f : 0.0f;
        stage.frame(0.25f * stage.step(), [&] {
            CHECK_NEAR(positionOf(scene, jumps).x, end - speed * 6.0f * 0.25f * stage.step(), 1e-4f);
            CHECK_NEAR(positionOf(scene, circles).x, 6.0f * 0.25f * stage.step(), 1e-4f);
        });
        stage.frame(0.75f * stage.step(), [&] {
            CHECK(positionOf(scene, jumps).x == end);
            CHECK_NEAR(positionOf(scene, circles).x, 6.0f * 0.25f * stage.step(), 1e-4f);
        });
    }
}

TEST("a thing that something else has moved since its Animation did is drawn there, and one that the frame moves stays where the frame put it") {
    Stage stage;
    Scene& scene = stage.scene;
    const Animation moving = slide({0.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f}, false);
    const EntityId pushed = addAnimated(scene, moving);
    const EntityId put    = addAnimated(scene, moving);
    const EntityId gone   = addAnimated(scene, moving);
    stage.tick();

    const glm::vec3 aside(0.0f, 0.0f, 5.0f);
    scene.get<Transform>(pushed).position += aside;
    const glm::vec3 pushedAt = positionOf(scene, pushed);
    stage.frame(0.5f * stage.step(), [&] {
        CHECK(positionOf(scene, pushed) == pushedAt);
        scene.get<Transform>(put).position = aside;
        scene.destroyEntity(gone);
    });
    CHECK(positionOf(scene, pushed) == pushedAt);
    CHECK(positionOf(scene, put) == aside);
}

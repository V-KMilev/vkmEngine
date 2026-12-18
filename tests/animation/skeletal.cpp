// An Animator poses a rig, blends clips, sends markers and places what hangs from the bones.

#include <string>
#include <vector>

#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/hierarchy_operations.h"
#include "system/animation/animation_events.h"
#include "system/animation/bone_socket_system.h"
#include "system/physics/drawn_ahead.h"

#include "harness/check.h"
#include "harness/rig.h"
#include "harness/watch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

glm::vec3 lowerAt(float degrees) { return glm::vec3(
    0.0f,
    1.0f,
    0.0f
) + aboutZ(degrees) * glm::vec3(0.0f, 1.0f, 0.0f); }

} // namespace

TEST("an Animator plays its clip on the tick and publishes the pose, for its rig and the meshes under it") {
    Game game;
    const SkeletonHandle rig = addRig(game.resources());
    const AnimationClipHandle turn = addTurn(game.resources(), "test:turn", 0.0f, 90.0f);
    const EntityId looped = addCharacter(game.scene(), rig, turn);
    const EntityId once   = addCharacter(game.scene(), rig, turn, {5.0f, 0.0f, 0.0f});
    game.scene().get<Animator>(once).looping = false;
    const EntityId skin = game.scene().createEntity();
    game.scene().add(skin, Transform{});
    HierarchyOperations::setParent(game.scene(), skin, looped);

    Watch& seen = watch(game);
    glm::vec3 halfway(0.0f);
    bool skinnedByRig = false;
    game.run(90, [&](int frame) {
        if (frame != 30) return;
        const PoseSlice* slice = seen.frame().poses->sliceOf(looped);
        halfway      = placeOf(boneIn(seen.frame().poses, looped, LOWER));
        skinnedByRig = slice && seen.frame().poses->sliceOf(skin) == slice;
    });

    CHECK_NEAR(halfway, lowerAt(45.0f), 1e-3f);
    CHECK(skinnedByRig);
    // The loop is halfway through its second lap, and the one-shot is held at its end.
    CHECK_NEAR(placeOf(boneIn(seen.frame().poses, looped, LOWER)), lowerAt(45.0f), 1e-3f);
    CHECK_NEAR(placeOf(boneIn(seen.frame().poses, once, LOWER)), lowerAt(90.0f), 1e-4f);
    CHECK(!game.scene().get<Animator>(once).playing);
    CHECK(game.scene().get<Animator>(looped).playing);
}

TEST("an entity ten thousand below its rig takes the rig's pose, and one below a rig of its own takes that one's") {
    Game game;
    Scene& scene = game.scene();
    const SkeletonHandle rig = addRig(game.resources());
    const AnimationClipHandle turn = addTurn(game.resources(), "test:turn", 0.0f, 90.0f);
    const EntityId outer = addCharacter(scene, rig, turn);
    EntityId below = outer;
    for (int i = 0; i < 10000; ++i) {
        const EntityId link = scene.createEntity();
        HierarchyOperations::setParent(scene, link, below);
        below = link;
    }
    const EntityId inner = addCharacter(scene, rig, turn);
    HierarchyOperations::setParent(scene, inner, below);
    const EntityId underInner = scene.createEntity();
    HierarchyOperations::setParent(scene, underInner, inner);

    Watch& seen = watch(game);
    game.run(1);
    const PoseBuffer& poses = *seen.frame().poses;
    REQUIRE(poses.sliceOf(outer));
    REQUIRE(poses.sliceOf(inner));
    CHECK(poses.sliceOf(below) == poses.sliceOf(outer));
    CHECK(poses.sliceOf(underInner) == poses.sliceOf(inner));
    CHECK(poses.sliceOf(inner) != poses.sliceOf(outer));
}

TEST("a skinned mesh off its rig's origin by more than a share of its own size is said once, and one off by less is not") {
    for (const float across : {1.0f, 1000.0f}) {
        Game game;
        Scene& scene = game.scene();
        const SkeletonHandle rig = addRig(game.resources());
        const AnimationClipHandle turn = addTurn(game.resources(), "test:turn", 0.0f, 90.0f);
        MeshAsset skinned;
        skinned.vertices.resize(2);
        skinned.vertices[1].position = glm::vec3(across, 0.0f, 0.0f);
        skinned.skin.resize(2);
        skinned.skeleton = RIG;
        skinned.computeAndSetBounds();
        const MeshHandle mesh = game.resources().add(std::move(skinned), "test:skin");
        const EntityId character = addCharacter(scene, rig, turn);
        const EntityId skin = scene.createEntity();
        Transform off;
        off.position = {0.0f, 0.001f, 0.0f};
        scene.add(skin, off);
        Mesh drawn;
        drawn.mesh = mesh;
        scene.add(skin, drawn);
        HierarchyOperations::setParent(scene, skin, character);

        game.run(2);
        // A millimeter is a thousandth of the small mesh, and a millionth of the large one.
        CHECK(countInLog("does not sit at its rig's origin") == 1);
    }
}

TEST("a world standing still moves no Animator's head, and a head set by hand shows in the pose at once") {
    Game game;
    const SkeletonHandle rig = addRig(game.resources());
    const EntityId walker    = addCharacter(
        game.scene(),
        rig,
        addTurn(game.resources(), "test:turn", 0.0f, 90.0f)
    );
    game.scene().get<Animator>(walker).time = 0.25f;

    Watch& seen = watch(game);
    game.run(10, {}, 0);

    CHECK_NEAR(placeOf(boneIn(seen.frame().poses, walker, LOWER)), lowerAt(22.5f), 1e-3f);
    CHECK(game.scene().get<Animator>(walker).time == 0.25f);
}

TEST("a crossfade blends two clips' poses over its length, and turned round mid-way it does not jump") {
    Game game;
    const SkeletonHandle rig = addRig(game.resources());
    const AnimationClipHandle left  = addLean(game.resources(), "test:left", 0.0f);
    const AnimationClipHandle right = addLean(game.resources(), "test:right", 2.0f);
    const EntityId walker = addCharacter(game.scene(), rig, left);
    Animator& animator = game.scene().get<Animator>(walker);

    // Turned back at tick 25, a quarter of the way over.
    Watch& seen = watch(game);
    std::vector<float> across;
    game.run(40, [&](int frame) {
        across.push_back(placeOf(boneIn(seen.frame().poses, walker, UPPER)).x);
        if (frame == 10) Animator::crossFadeTo(animator, right, 1.0f, AnimationEnd::Loop);
        if (frame == 25) Animator::crossFadeTo(animator, left, 1.0f, AnimationEnd::Loop);
    });

    CHECK(across[9] == 0.0f);
    CHECK_NEAR(across[15], 2.0f * 6.0f / 60.0f, 1e-4f);
    CHECK_NEAR(across[24], 0.5f, 1e-4f);
    CHECK_NEAR(across[25], 2.0f * (0.25f - 1.0f / 60.0f), 1e-4f);
    CHECK_NEAR(across[39], 0.0f, 1e-4f);
    CHECK(animator.clip == left);
    CHECK(!animator.fadeFrom);
}

TEST("Animator::clipForSpeed picks the clip of the fastest boundary a speed clears by the band, and keeps the clip playing until the speed falls the band below its own") {
    World world;
    const AnimationClipHandle idle = world.resources.add(emptyClip(1.0f), "test:idle");
    const AnimationClipHandle walk = world.resources.add(emptyClip(1.0f), "test:walk");
    const AnimationClipHandle run  = world.resources.add(emptyClip(1.0f), "test:run");
    Animator animator;
    animator.speedClips = {{idle, 0.0f}, {walk, 1.0f}, {run, 4.0f}};
    const auto at = [&](float speed) { return Animator::clipForSpeed(animator, speed); };
    const float up   = 1.0f + Animator::SPEED_BAND + 0.01f;
    const float down = 1.0f - Animator::SPEED_BAND - 0.01f;

    // A speed must be past a boundary by the band to take its clip.
    for (const AnimationClipHandle playing : {idle, AnimationClipHandle{}}) {
        animator.clip = playing;
        CHECK(at(0.0f) == idle);
        CHECK(at(1.0f) == idle);
        CHECK(at(1.0f * up) == walk);
        CHECK(at(4.0f) == walk);
        CHECK(at(4.0f * up) == run);
    }
    animator.clip = walk;
    CHECK(at(1.0f * (down + 0.02f)) == walk);
    CHECK(at(1.0f * down) == idle);
    CHECK(at(4.0f) == walk);
    CHECK(at(4.0f * up) == run);
    animator.clip = run;
    CHECK(at(4.0f * (down + 0.02f)) == run);
    CHECK(at(4.0f * down) == walk);
    CHECK(at(0.0f) == idle);

    animator.speedClips.clear();
    CHECK(!at(4.0f));
}

TEST("Animator::adjust turns, moves and scales a bone after the clip, its subtree following") {
    Game game;
    const SkeletonHandle rig = addRig(game.resources());
    const EntityId walker    = addCharacter(
        game.scene(),
        rig,
        addTurn(game.resources(), "test:held", 30.0f, 30.0f)
    );
    std::vector<BoneAdjust>& adjust = game.scene().get<Animator>(walker).adjust;
    auto entry = [](float degrees, const glm::vec3& offset, float scale, bool absolute) {
        BoneAdjust a;
        a.bone     = UPPER;
        a.rotation = aboutZ(degrees);
        a.offset   = offset;
        a.scale    = scale;
        a.absolute = absolute;
        return a;
    };

    Watch& seen = watch(game);
    std::vector<glm::vec3> lower;
    game.run(6, [&](int frame) {
        lower.push_back(placeOf(boneIn(seen.frame().poses, walker, LOWER)));
        adjust.clear();
        if (frame == 1) adjust.push_back(entry(60.0f, glm::vec3(0.0f), 1.0f, false));
        if (frame == 2) adjust.push_back(entry(0.0f, {0.0f, 0.0f, 0.5f}, 1.0f, false));
        if (frame == 3) adjust.push_back(entry(0.0f, glm::vec3(0.0f), 2.0f, false));
        if (frame == 4) adjust.push_back(entry(0.0f, glm::vec3(0.0f), 1.0f, true));
        if (frame == 5) {
            adjust.push_back(entry(60.0f, glm::vec3(0.0f), 1.0f, false));
            adjust.back().bone = 7;
        }
    });

    CHECK_NEAR(lower[0], lowerAt(30.0f), 1e-4f);
    CHECK_NEAR(lower[1], lowerAt(90.0f), 1e-4f);
    CHECK_NEAR(lower[2], lowerAt(30.0f) + glm::vec3(0.0f, 0.0f, 0.5f), 1e-4f);
    CHECK_NEAR(lower[3], glm::vec3(0.0f, 1.0f, 0.0f) + aboutZ(30.0f) * glm::vec3(0.0f, 2.0f, 0.0f), 1e-4f);
    CHECK_NEAR(lower[4], lowerAt(0.0f), 1e-4f);
    // A bone that the rig does not have.
    CHECK_NEAR(lower[5], lowerAt(30.0f), 1e-4f);
}

TEST("a clip's markers are announced once each as the head passes them, a loop's start as it wraps") {
    Game game;
    const SkeletonHandle rig  = addRig(game.resources());
    AnimationClipAsset stride = emptyClip(1.0f);
    stride.markers = {{"start", 0.0f}, {"left", 0.31f}, {"right", 0.81f}};
    const AnimationClipHandle clip = game.resources().add(std::move(stride), "test:stride");
    const EntityId walker = addCharacter(game.scene(), rig, clip);
    const EntityId idle   = addCharacter(game.scene(), rig, clip);
    game.scene().get<Animator>(idle).playOnStart = false;

    std::vector<AnimationEvent> heard;
    game.events().subscribe<AnimationEvent>([&](const AnimationEvent& e) { heard.push_back(e); });
    game.run(110);

    std::vector<std::string> names;
    for (const AnimationEvent& e : heard) {
        CHECK(e.entity == walker);
        names.push_back(e.marker);
    }
    CHECK(names == std::vector<std::string>({"left", "right", "start", "left", "right"}));
}

TEST("a BoneSocket holds its child on its bone, at its offset, every frame") {
    Game game;
    Scene& scene = game.scene();
    const SkeletonHandle rig = addRig(game.resources());
    AnimationClipHandle turn = addTurn(game.resources(), "test:turn", 0.0f, 90.0f);
    const EntityId walker = addCharacter(scene, rig, turn, {5.0f, 0.0f, 0.0f});
    scene.get<Animator>(walker).looping = false;
    auto socketUnder = [&](EntityId parent) {
        const EntityId id = scene.createEntity();
        scene.add(id, Transform{});
        BoneSocket socket;
        socket.bone            = "lower";
        socket.offset.position = {0.0f, 0.5f, 0.0f};
        scene.add(id, socket);
        HierarchyOperations::setParent(scene, id, parent);
        return id;
    };
    const EntityId hat = socketUnder(walker);
    // The socket is under a mesh of the rig, which is refused.
    const EntityId body = scene.createEntity();
    scene.add(body, Transform{});
    HierarchyOperations::setParent(scene, body, walker);
    socketUnder(body);

    const auto worldOf = [&](EntityId id) { return glm::vec3(scene.get<WorldTransform>(id).model[3]); };
    glm::vec3 turning(0.0f);
    game.run(90, [&](int frame) {
        if (frame == 30) turning = worldOf(hat);
    });

    const glm::vec3 rigAt(5.0f, 0.0f, 0.0f);
    CHECK_NEAR(turning, rigAt + lowerAt(45.0f) + aboutZ(45.0f) * glm::vec3(0.0f, 0.5f, 0.0f), 1e-3f);
    CHECK_NEAR(worldOf(hat), rigAt + lowerAt(90.0f) + glm::vec3(-0.5f, 0.0f, 0.0f), 1e-3f);
    CHECK(countInLog("is not a direct child of a rig") == 1);
}

TEST("a tick finds a socket where the tick's pose put it, wherever a frame between ticks drew it") {
    World world;
    const EntityId rigged = addCharacter(world.scene, addRig(world.resources), {});
    const EntityId hat    = world.scene.createEntity();
    world.scene.add(hat, Transform{});
    BoneSocket socket;
    socket.bone = "lower";
    world.scene.add(hat, socket);
    HierarchyOperations::setParent(world.scene, hat, rigged);

    // The tick's pose is the bind pose, and the drawn one has lower a meter further along X.
    const auto posed = [&](PoseBuffer& poses, const glm::vec3& lowerOffBind) {
        const uint32_t slice = poses.addSlice(3);
        poses.mapEntity(rigged, slice);
        const PoseWrite out = poses.writeTo(slice);
        for (const int32_t bone : {ROOT, UPPER, LOWER}) {
            const float up = static_cast<float>(bone);
            out.global[bone] = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, up, 0.0f));
        }
        out.global[LOWER] = glm::translate(out.global[LOWER], lowerOffBind);
    };
    PoseBuffer tick, drawn;
    posed(tick, glm::vec3(0.0f));
    posed(drawn, {1.0f, 0.0f, 0.0f});

    BoneSocketSystem sockets;
    DrawnAhead ahead;
    world.ctx.poses = &tick;
    sockets.fixedUpdate(world.ctx);
    const glm::vec3 placed = world.scene.get<Transform>(hat).position;

    // A frame 8 ms past its tick, as Engine::run draws it.
    ahead.carry(world.scene, world.net, 0.008f, world.clock.fixedStep());
    world.ctx.poses = &drawn;
    sockets.update(world.ctx);
    const glm::vec3 shown = world.scene.get<Transform>(hat).position;
    ahead.putBack(world.scene);

    CHECK_NEAR(placed, glm::vec3(0.0f, 2.0f, 0.0f), 1e-6f);
    CHECK_NEAR(shown, glm::vec3(1.0f, 2.0f, 0.0f), 1e-6f);
    CHECK(world.scene.get<Transform>(hat).position == placed);
}

TEST("a socketed item a frame drops, unsockets or hangs from another parent stays where that frame put it") {
    World world;
    const EntityId rigged = addCharacter(world.scene, addRig(world.resources), {});
    const EntityId rack   = world.scene.createEntity();
    world.scene.add(rack, Transform{});
    const auto held = [&] {
        const EntityId item = world.scene.createEntity();
        world.scene.add(item, Transform{});
        BoneSocket socket;
        socket.bone = "lower";
        world.scene.add(item, socket);
        HierarchyOperations::setParent(world.scene, item, rigged);
        return item;
    };
    const EntityId hat   = held();
    const EntityId sword = held();
    const EntityId torch = held();

    PoseBuffer poses;
    const uint32_t slice = poses.addSlice(3);
    poses.mapEntity(rigged, slice);
    const PoseWrite out = poses.writeTo(slice);
    for (const int32_t bone : {ROOT, UPPER, LOWER}) out.global[bone] = glm::mat4(1.0f);
    BoneSocketSystem sockets;
    world.ctx.poses = &poses;
    sockets.fixedUpdate(world.ctx);

    // Between ticks, the hat is dropped, the sword moves to the rack, and the torch leaves its bone but stays the character's child.
    DrawnAhead ahead;
    ahead.carry(world.scene, world.net, 0.008f, world.clock.fixedStep());
    sockets.update(world.ctx);
    const glm::vec3 dropped(3.0f, 0.0f, 1.0f);
    const glm::vec3 racked(0.0f, 1.0f, 0.0f);
    world.scene.remove<BoneSocket>(hat);
    HierarchyOperations::removeFromParent(world.scene, hat);
    world.scene.get<Transform>(hat).position = dropped;
    HierarchyOperations::setParent(world.scene, sword, rack);
    world.scene.get<Transform>(sword).position = racked;
    const glm::vec3 lowered(0.0f, -1.0f, 0.5f);
    world.scene.remove<BoneSocket>(torch);
    world.scene.get<Transform>(torch).position = lowered;
    ahead.putBack(world.scene);

    CHECK(world.scene.get<Transform>(hat).position == dropped);
    CHECK(world.scene.get<Transform>(sword).position == racked);
    CHECK(world.scene.get<Transform>(torch).position == lowered);
}

TEST("a clip made for another rig holds the bind pose, and says so once") {
    Game game;
    const SkeletonHandle rig   = addRig(game.resources());
    AnimationClipAsset foreign = emptyClip(1.0f);
    foreign.skeleton              = "test:another";
    foreign.rotationTimes         = {0.0f};
    foreign.rotations             = {aboutZ(90.0f)};
    foreign.bones[UPPER].rotation = {0, 1};
    const EntityId walker = addCharacter(
        game.scene(),
        rig,
        game.resources().add(std::move(foreign), "test:foreign")
    );

    Watch& seen = watch(game);
    game.run(10);

    CHECK_NEAR(placeOf(boneIn(seen.frame().poses, walker, LOWER)), lowerAt(0.0f), 1e-5f);
    CHECK(countInLog("does not fit rig") == 1);
}

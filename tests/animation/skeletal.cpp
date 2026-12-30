// An Animator poses a rig, blends clips, sends markers and places what hangs from the bones.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "base/event/event_bus.h"
#include "core/clock.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/animation/animation_events.h"
#include "system/animation/bone_socket_system.h"
#include "system/animation/playback.h"
#include "system/animation/pose/scene_pose.h"
#include "system/animation/skeletal_animation_system.h"
#include "system/physics/drawn_ahead.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/rig.h"
#include "harness/scratch.h"
#include "harness/watch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// Turns each bone given by its degrees about Z in the first frame, and far from it in the last.
AnimationClipHandle addPose(
    ResourceManager& resources,
    const std::string& name,
    const std::vector<std::pair<int32_t, float>>& turns
) {
    AnimationClipAsset clip = emptyClip(1.0f);
    for (const auto& [bone, degrees] : turns) {
        clip.bones[static_cast<size_t>(bone)].rotation = {static_cast<uint32_t>(clip.rotations.size()), 2};
        clip.rotationTimes.insert(clip.rotationTimes.end(), {0.0f, 1.0f});
        clip.rotations.insert(clip.rotations.end(), {aboutZ(degrees), aboutZ(degrees + 90.0f)});
    }
    return resources.add(std::move(clip), name);
}

// How far a bone of the test rig is turned about Z in the rig's space, in degrees.
float turnOf(const PoseBuffer* poses, EntityId character, int32_t bone) {
    const glm::vec3 up = glm::vec3(boneIn(poses, character, bone)[1]);
    return glm::degrees(std::atan2(-up.x, up.y));
}

glm::vec3 lowerAt(float degrees) { return glm::vec3(
    0.0f,
    1.0f,
    0.0f
) + aboutZ(degrees) * glm::vec3(0.0f, 1.0f, 0.0f); }

// Swings upper about Z from @p from to @p to degrees and back in a second, so it loops without a jump.
AnimationClipHandle addSwing(ResourceManager& resources, const std::string& name, float from, float to) {
    AnimationClipAsset clip = emptyClip(1.0f);
    clip.rotationTimes         = {0.0f, 0.5f, 1.0f};
    clip.rotations             = {aboutZ(from), aboutZ(to), aboutZ(from)};
    clip.bones[UPPER].rotation = {0, 3};
    return resources.add(std::move(clip), name);
}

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

TEST("a world standing still, whatever holds it, moves no Animator's head, and a head set by hand shows in the pose at once") {
    const std::function<void(Game&)> holds[] = {
        [](Game& game) { game.clock().setPaused(true); },
        [](Game& game) { game.clock().setGamePaused(true); },
        [](Game& game) { game.clock().setTimeScale(0.0f); },
        [](Game& game) {
            UICanvas menu;
            menu.pausesGame = true;
            game.scene().add(game.scene().createEntity(), menu);
        },
    };
    for (const auto& hold : holds) {
        Game game;
        const SkeletonHandle rig = addRig(game.resources());
        const EntityId walker    = addCharacter(
            game.scene(),
            rig,
            addTurn(game.resources(), "test:turn", 0.0f, 90.0f)
        );

        Watch& seen = watch(game);
        game.run(10, [&](int frame) {
            if (frame == 1) {
                game.clock().setPaused(false);
                hold(game);
            }
            if (frame == 9) game.scene().get<Animator>(walker).time = 0.25f;
        }, 0);

        CHECK_NEAR(placeOf(boneIn(seen.frame().poses, walker, LOWER)), lowerAt(22.5f), 1e-3f);
        CHECK(game.scene().get<Animator>(walker).time == 0.25f);
    }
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

TEST("a fade that comes in the middle of another starts from the pose shown, so no bone jumps between two frames") {
    Game game;
    const SkeletonHandle rig = addRig(game.resources());
    const AnimationClipHandle idle = addSwing(game.resources(), "test:idle", 0.0f, 0.0f);
    const AnimationClipHandle walk = addSwing(game.resources(), "test:walk", 30.0f, 60.0f);
    const AnimationClipHandle jog  = addSwing(game.resources(), "test:jog", 90.0f, 120.0f);
    const EntityId walker = addCharacter(game.scene(), rig, idle);
    Animator& animator = game.scene().get<Animator>(walker);
    const float fade = 0.5f;
    const auto fadeTo = [&](AnimationClipHandle clip) { Animator::crossFadeTo(animator, clip, fade, AnimationEnd::Loop); };

    // Each change after the first comes before the last fade is over, so it fades from a held pose, and the last two come in one frame.
    Watch& seen = watch(game);
    std::vector<std::vector<glm::vec3>> frames;
    game.run(110, [&](int frame) {
        std::vector<glm::vec3>& bones = frames.emplace_back();
        for (const int32_t bone : {ROOT, UPPER, LOWER}) bones.push_back(placeOf(boneIn(seen.frame().poses, walker, bone)));
        if (frame == 10) fadeTo(walk);
        if (frame == 25) fadeTo(jog);
        if (frame == 40) fadeTo(walk);
        if (frame == 60) {
            fadeTo(idle);
            fadeTo(jog);
        }
    });

    // Lower is a meter from where upper turns. A clip turns it at 60 degrees a second, and a fade at most the widest gap between two poses, 120 degrees, over its length.
    const float tick  = game.clock().fixedStep();
    const float reach = glm::radians(60.0f + 120.0f / fade) * tick;
    float widest = 0.0f;
    for (size_t i = 1; i < frames.size(); ++i) {
        for (size_t bone = 0; bone < frames[i].size(); ++bone) {
            widest = std::max(widest, glm::distance(frames[i][bone], frames[i - 1][bone]));
        }
    }
    CHECK(widest <= reach);
    CHECK(animator.clip == jog);
    CHECK(!animator.fadeFrom);
    CHECK(animator.fadePose.empty());
    const glm::vec3 lower = frames.back()[LOWER] - frames.back()[UPPER];
    const float degrees   = glm::degrees(std::atan2(-lower.x, lower.y));
    CHECK(degrees >= 90.0f - 1e-3f);
    CHECK(degrees <= 120.0f + 1e-3f);
}

TEST("a clip that holds stays on its last pose, and plays again once another has played or it is set to") {
    Game game;
    const SkeletonHandle rig = addRig(game.resources());
    const AnimationClipHandle still = addTurn(game.resources(), "test:still", 0.0f, 0.0f);
    const AnimationClipHandle lift  = addTurn(game.resources(), "test:lift", 0.0f, 90.0f);
    const EntityId holder = addCharacter(game.scene(), rig, still);
    Animator& animator = game.scene().get<Animator>(holder);

    // It runs out in frame 61, two thirds into its fade in. It plays again from frame 180, from 265 while it still fades out, and from 330 as a loop.
    Watch& seen  = watch(game);
    float turned = 0.0f;
    float held   = 0.0f;
    float back   = 0.0f;
    game.run(360, [&](int frame) {
        const float now = turnOf(seen.frame().poses, holder, UPPER);
        if (frame <= 180) back = std::max(back, turned - now);
        if (frame == 180) held = now;
        turned = now;
        // Half a second into it again.
        for (const int half : {210, 295, 360}) if (frame == half) CHECK_NEAR(now, 45.0f, 0.1f);

        const bool another = frame >= 250 && frame < 265;
        if (frame <= 120 || another) Animator::crossFadeTo(animator, still, 1.5f, AnimationEnd::Loop);
        if (frame >= 330)            Animator::crossFadeTo(animator, lift, 0.0f, AnimationEnd::Loop);
        else if (!another)           Animator::crossFadeTo(animator, lift, 1.5f, AnimationEnd::Hold);
        if (frame == 180) animator.playing = true;
    });

    CHECK(back < 0.01f);
    CHECK_NEAR(held, 90.0f, 0.01f);
}

TEST("a clip leads into the next as it runs out, each tick's pose on the way, asked for once or in every tick, and starts again once the next was asked for") {
    for (const bool everyTick : {false, true}) {
        std::printf("  asked %s\n", everyTick ? "in every tick" : "once");
        World world;
        const SkeletonHandle rig = addRig(world.resources);
        const AnimationClipHandle lift  = addTurn(world.resources, "test:lift", 0.0f, 90.0f);
        const AnimationClipHandle lower = addTurn(world.resources, "test:lower", 90.0f, 0.0f);
        const EntityId holder = addCharacter(world.scene, rig, lower);
        Animator& animator = world.scene.get<Animator>(holder);

        // Lift takes a second, and lower then repeats. In tick 200 lower is asked for by itself, and lift again after it.
        SkeletalAnimationSystem rigs;
        std::vector<float> turned;
        for (int tick = 1; tick <= 300; ++tick) {
            if (tick == 200) Animator::crossFadeTo(animator, lower, 0.0f, AnimationEnd::Loop);
            else if (everyTick || tick == 1 || tick == 201) Animator::crossFadeThen(animator, lift, lower, 0.0f);
            world.tick(rigs);
            turned.push_back(turnOf(world.poses, holder, UPPER));
        }

        const auto at = [&](int tick) { return turned[static_cast<size_t>(tick - 1)]; };
        CHECK(at(20) < at(40));
        CHECK(at(80) > at(100));
        CHECK(at(140) > at(160));
        CHECK(at(220) < at(240));
        CHECK(at(280) > at(299));
        // Both clips turn by 1.5 degrees in a tick, and meet at 90.
        for (int tick = 50; tick <= 70; ++tick) CHECK_NEAR(at(tick), at(tick - 1), 1.6f);
    }
}

TEST("a clip that leads into the next starts again at each press, while it plays, as it has run out, while it fades out and after") {
    constexpr float FADE  = 0.2f;
    constexpr int   LATER = 20;  // Ticks after the second press, past the fade and where the two clips stand far apart.
    // Lift runs out in tick 64.
    for (const int press : {30, 65, 70, 100}) {
        std::printf("  pressed again in tick %d\n", press);
        World world;
        const SkeletonHandle rig = addRig(world.resources);
        const AnimationClipHandle lift  = addTurn(world.resources, "test:lift", 0.0f, 90.0f);
        const AnimationClipHandle lower = addTurn(world.resources, "test:lower", 90.0f, 0.0f);
        const EntityId holder = addCharacter(world.scene, rig, lower);
        Animator& animator = world.scene.get<Animator>(holder);

        SkeletalAnimationSystem rigs;
        for (int tick = 1; tick <= press + LATER; ++tick) {
            if (tick == 1 || tick == press) {
                Animator::crossFadeTo(animator, lower, FADE, AnimationEnd::Loop);
                Animator::crossFadeThen(animator, lift, lower, FADE);
            }
            world.tick(rigs);
        }
        // Lift turns by 90 degrees in a second.
        CHECK_NEAR(turnOf(world.poses, holder, UPPER), 90.0f * world.clock.fixedStep() * (LATER + 1), 0.01f);
    }
}

TEST("Animator::speedClipFor picks the fastest clip that a speed clears, and keeps it until the speed falls well below it") {
    World world;
    const AnimationClipHandle idle  = world.resources.add(emptyClip(1.0f), "test:idle");
    const AnimationClipHandle low   = world.resources.add(emptyClip(1.0f), "test:low");
    const AnimationClipHandle walk  = world.resources.add(emptyClip(1.0f), "test:walk");
    const AnimationClipHandle creep = world.resources.add(emptyClip(1.0f), "test:creep");
    const AnimationClipHandle run   = world.resources.add(emptyClip(1.0f), "test:run");
    Animator animator;
    animator.speedClips = {
        {idle, 0.0f},
        {low, 0.0f, Stance::Crouched},
        {walk, 1.0f},
        {creep, 1.0f, Stance::Crouched},
        {run, 4.0f},
    };
    const auto at = [&](float speed, Stance stance = Stance::Standing) -> AnimationClipHandle {
        const SpeedClip* chosen = Animator::speedClipFor(animator, speed, stance);
        if (!chosen) return {};
        return chosen->clip;
    };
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

    // A clip of the other stance holds no band.
    CHECK(at(1.0f, Stance::Crouched) == low);
    CHECK(at(1.0f * up, Stance::Crouched) == creep);
    animator.speedClips.resize(1);
    CHECK(!at(0.0f, Stance::Crouched));
}

TEST("a clip plays at its pace times the Animator's speed, and a speed clip keeps pace with the character") {
    World world;
    const AnimationClipHandle walk = world.resources.add(emptyClip(10.0f), "test:walk");
    const AnimationClipHandle jump = world.resources.add(emptyClip(10.0f), "test:jump");
    const SpeedClip own{walk, 0.5f, Stance::Standing, 2.0f};
    const SpeedClip unpaced{walk, 0.5f};
    CHECK(Animator::paceFor(own, 1.0f) == 0.5f);
    CHECK(Animator::paceFor(own, 0.0f) == 0.0f);
    CHECK(Animator::paceFor(own, -1.0f) == 0.0f);
    CHECK(Animator::paceFor(own, 1e3f) == MAX_PLAY_SPEED);
    CHECK(Animator::paceFor(unpaced, 7.0f) == 1.0f);

    Animator animator;
    Animator::crossFadeTo(animator, walk, 0.0f, AnimationEnd::Loop);
    animator.speed = 2.0f;
    animator.pace  = 0.75f;
    advancePlayback(animator, 10.0f, 0.0f, 1.0f);
    CHECK_NEAR(animator.time, 1.5f, 1e-6f);
    Animator::crossFadeTo(animator, walk, 0.2f, AnimationEnd::Loop);
    CHECK(animator.pace == 0.75f);
    Animator::crossFadeTo(animator, jump, 4.0f, AnimationEnd::Hold);
    CHECK(animator.pace == 1.0f);

    // The clip that fades out keeps its own pace, and so does the one that a turn round sends out.
    animator.pace = 0.5f;
    advancePlayback(animator, 10.0f, 10.0f, 1.0f);
    CHECK_NEAR(animator.time, 1.0f, 1e-6f);
    CHECK_NEAR(animator.fadeTime, 3.0f, 1e-6f);
    Animator::crossFadeTo(animator, walk, 4.0f, AnimationEnd::Loop);
    advancePlayback(animator, 10.0f, 10.0f, 0.5f);
    CHECK_NEAR(animator.time, 4.0f, 1e-6f);
    CHECK_NEAR(animator.fadeTime, 1.5f, 1e-6f);
}

TEST("Animator::adjust turns, moves and scales a bone after the clip by its weight, its subtree following") {
    Game game;
    const SkeletonHandle rig = addRig(game.resources());
    const EntityId walker    = addCharacter(
        game.scene(),
        rig,
        addTurn(game.resources(), "test:held", 30.0f, 30.0f)
    );
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const glm::vec3 out(0.0f, 0.0f, 0.5f);
    const glm::vec3 still(0.0f);
    struct Row {
        BoneAdjust adjust;
        glm::vec3  lower;
    };
    std::vector<Row> rows = {
        {{UPPER, aboutZ(60.0f), still, 1.0f, false}, lowerAt(90.0f)},
        {{UPPER, aboutZ(0.0f), out, 1.0f, false}, lowerAt(30.0f) + out},
        {{UPPER, aboutZ(0.0f), still, 2.0f, false}, up + aboutZ(30.0f) * (2.0f * up)},
        {{UPPER, aboutZ(0.0f), still, 1.0f, true}, lowerAt(0.0f)},
        // A bone that the rig does not have.
        {{7, aboutZ(60.0f), still, 1.0f, false}, lowerAt(30.0f)},
    };
    // Either way the whole change turns the bone to 90 degrees, moves it and doubles it.
    for (const bool absolute : {false, true}) {
        const auto change = [&](float weight) { return BoneAdjust{UPPER, aboutZ(absolute ? 90.0f : 60.0f), out, 2.0f, absolute, weight}; };
        for (const float none : {0.0f, -1.0f}) rows.push_back({change(none), lowerAt(30.0f)});
        for (const float whole : {1.0f, 2.0f}) rows.push_back({change(whole), up + out + aboutZ(90.0f) * (2.0f * up)});
        rows.push_back({change(0.5f), up + 0.5f * out + aboutZ(60.0f) * (1.5f * up)});
    }

    // Each frame shows the adjust that the frame before it left.
    Watch& seen    = watch(game);
    const int last = static_cast<int>(rows.size());
    game.run(last + 1, [&](int frame) {
        const glm::vec3 lower = placeOf(boneIn(seen.frame().poses, walker, LOWER));
        if (frame > 1) CHECK_NEAR(lower, rows[static_cast<size_t>(frame - 2)].lower, 1e-4f);
        if (frame <= last) game.scene().get<Animator>(walker).adjust = {rows[static_cast<size_t>(frame - 1)].adjust};
    });
}

TEST("an overlay keeps the bones that its clip turns as the first frame has them, the topmost level in the rig's space on a body that turns under it and the rest by their own turns, and leaves the others") {
    Game game;
    const SkeletonHandle rig = addRig(game.resources());
    // The body turns at the root and the upper bone. Its arm is both bones above the root, and its hand the last alone.
    AnimationClipAsset body = emptyClip(1.0f);
    body.rotationTimes         = {0.0f, 1.0f};
    body.rotations             = {aboutZ(0.0f), aboutZ(60.0f)};
    body.bones[ROOT].rotation  = {0, 2};
    body.bones[UPPER].rotation = {0, 2};
    const AnimationClipHandle turning = game.resources().add(std::move(body), "test:turning");
    const EntityId arm  = addCharacter(game.scene(), rig, turning);
    const EntityId hand = addCharacter(game.scene(), rig, turning);
    const EntityId bare = addCharacter(game.scene(), rig, turning);
    Animator::overlay(
        game.scene().get<Animator>(arm),
        addPose(game.resources(), "test:arm", {{UPPER, 40.0f}, {LOWER, 20.0f}}),
        0.0f
    );
    Animator::overlay(
        game.scene().get<Animator>(hand),
        addPose(game.resources(), "test:hand", {{LOWER, -30.0f}}),
        0.0f
    );

    Watch& seen = watch(game);
    const int frames = 40;
    float turned    = 0.0f;
    float armOff    = 0.0f;
    float handOff   = 0.0f;
    float othersOff = 0.0f;
    game.run(frames, [&](int frame) {
        if (frame == frames) return;
        const PoseBuffer* poses = seen.frame().poses;
        turned    = turnOf(poses, bare, UPPER);
        armOff    = std::max(armOff, std::fabs(turnOf(poses, arm, UPPER) - 40.0f));
        armOff    = std::max(armOff, std::fabs(turnOf(poses, arm, LOWER) - 60.0f));
        handOff   = std::max(handOff, std::fabs(turnOf(poses, hand, LOWER) + 30.0f));
        othersOff = std::max(othersOff, std::fabs(turnOf(poses, arm, ROOT) - turnOf(poses, bare, ROOT)));
        othersOff = std::max(othersOff, std::fabs(turnOf(poses, hand, UPPER) - turned));
        // For the last frame, whose arm takes along the hand of the same overlay.
        if (frame != frames - 1) return;
        BoneAdjust lift;
        lift.bone     = UPPER;
        lift.rotation = aboutZ(90.0f);
        lift.absolute = true;
        game.scene().get<Animator>(arm).adjust = {lift};
    });

    CHECK(turned > 45.0f);
    CHECK(armOff < 0.01f);
    CHECK(handOff < 0.01f);
    CHECK(othersOff < 0.01f);
    CHECK_NEAR(turnOf(seen.frame().poses, arm, LOWER), 110.0f, 0.01f);
}

TEST("an overlay fades in, straight across to another and out, no bone further in a tick than its share, and cuts in whole") {
    Game game;
    const SkeletonHandle rig = addRig(game.resources());
    const AnimationClipHandle still = addTurn(game.resources(), "test:still", 0.0f, 0.0f);
    const EntityId holder = addCharacter(game.scene(), rig, still);
    const AnimationClipHandle rifle  = addPose(game.resources(), "test:rifle", {{UPPER, 40.0f}});
    const AnimationClipHandle pistol = addPose(game.resources(), "test:pistol", {{UPPER, 80.0f}});
    Animator& animator = game.scene().get<Animator>(holder);
    const float fade = 0.5f;
    const int ticks = 30;
    const int cut   = 4 * ticks;

    Watch& seen = watch(game);
    std::vector<float> turned;
    game.run(cut + 15, [&](int frame) {
        turned.push_back(turnOf(seen.frame().poses, holder, UPPER));
        if (frame == cut) CHECK(animator.overlays.empty());
        // Asked again in every frame, as a behavior does.
        if (frame <= ticks + 5)          Animator::overlay(animator, rifle, fade);
        else if (frame <= 2 * ticks + 5) Animator::overlay(animator, pistol, fade);
        else if (frame < cut)            Animator::overlay(animator, {}, fade);
        // The second time, the pistol is taking over from it.
        if (frame == cut || frame == cut + 10)    Animator::overlay(animator, rifle, 0.0f);
        else if (frame > cut && frame < cut + 10) Animator::overlay(animator, pistol, fade);
    });

    const auto at = [&](int frame) { return turned[static_cast<size_t>(frame - 1)]; };
    CHECK_NEAR(at(1), 0.0f, 0.01f);
    CHECK_NEAR(at(1 + ticks / 2), 20.0f, 0.1f);
    CHECK_NEAR(at(ticks + 5), 40.0f, 0.01f);
    CHECK_NEAR(at(ticks + 5 + ticks / 2), 60.0f, 80.0f / ticks);
    CHECK_NEAR(at(2 * ticks + 5), 80.0f, 80.0f / ticks);
    CHECK_NEAR(at(cut), 0.0f, 0.01f);
    bool straight = true;
    float step    = 0.0f;
    for (int frame = 2; frame <= cut; ++frame) {
        const float change = at(frame) - at(frame - 1);
        step     = std::max(step, std::fabs(change));
        straight = straight && (frame > 2 * ticks + 5 || change > -0.01f);
    }
    CHECK(straight);
    CHECK(step <= 80.0f / ticks + 0.1f);

    CHECK_NEAR(at(cut + 1), 40.0f, 0.01f);
    CHECK(at(cut + 10) > 45.0f);
    CHECK_NEAR(at(cut + 15), 40.0f, 0.01f);
}

TEST("BoneAdjust::aimed points a bone along a direction in the rig's axes from any bind pose, and changes nothing for a bone the rig lacks") {
    Game game;
    SkeletonAsset leaning;
    leaning.bones = {{"root", -1}, {"upper", ROOT}, {"lower", UPPER}};
    leaning.bindPose.resize(3);
    leaning.bindPose[UPPER].position = {0.0f, 1.0f, 0.0f};
    leaning.bindPose[UPPER].rotation = aboutZ(30.0f);
    leaning.bindPose[LOWER].position = {0.3f, 1.0f, 0.0f};
    glm::mat4 bind(1.0f);
    for (const BonePose& pose : leaning.bindPose) {
        bind = bind * Transform::computeModelMatrix(Transform::fromPose(pose));
        leaning.inverseBind.push_back(glm::inverse(bind));
    }
    const glm::vec3 toward(1.0f, 0.0f, 2.0f);
    const BoneAdjust aim = BoneAdjust::aimed(leaning, UPPER, LOWER, toward);
    CHECK(BoneAdjust::aimed(leaning, 3, LOWER, toward).bone == -1);
    CHECK(BoneAdjust::aimed(leaning, UPPER, -1, toward).bone == -1);
    CHECK(BoneAdjust::aimed(leaning, UPPER, LOWER, glm::vec3(0.0f)).bone == -1);

    const SkeletonHandle rig = game.resources().add(std::move(leaning), RIG);
    const AnimationClipHandle sway = addTurn(game.resources(), "test:sway", 0.0f, 90.0f);
    const EntityId archer = addCharacter(game.scene(), rig, sway);
    game.scene().get<Animator>(archer).adjust = {aim};
    Watch& seen = watch(game);
    game.run(10);

    const glm::vec3 along = placeOf(boneIn(seen.frame().poses, archer, LOWER))
        - placeOf(boneIn(seen.frame().poses, archer, UPPER));
    CHECK_NEAR(glm::normalize(along), glm::normalize(toward), 1e-5f);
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

TEST("a tick finds a socket where its own pose put it, wherever a frame drew it, unless the frame took the item off its bone") {
    World world;
    Scene& scene = world.scene;
    const EntityId rigged = addCharacter(scene, addRig(world.resources), {});
    const EntityId rack   = scene.createEntity();
    scene.add(rack, Transform{});
    const auto held = [&] {
        const EntityId item = scene.createEntity();
        scene.add(item, Transform{});
        BoneSocket socket;
        socket.bone = "lower";
        scene.add(item, socket);
        HierarchyOperations::setParent(scene, item, rigged);
        return item;
    };
    const EntityId hat   = held();
    const EntityId sword = held();
    const EntityId torch = held();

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
    world.poses = &tick;
    sockets.fixedUpdate(world);
    const glm::vec3 placed = scene.get<Transform>(hat).position;

    // A frame 8 ms past its tick, as Engine::run draws it.
    ahead.carry(scene, world.net, 0.008f, world.clock.fixedStep(), {});
    world.poses = &drawn;
    sockets.update(world);
    const glm::vec3 shown = scene.get<Transform>(hat).position;
    const glm::vec3 aside(3.0f, 0.0f, 1.0f);
    HierarchyOperations::setParent(scene, sword, rack);
    scene.remove<BoneSocket>(torch);
    for (const EntityId taken : {sword, torch}) scene.get<Transform>(taken).position = aside;
    ahead.putBack(scene);

    CHECK_NEAR(placed, glm::vec3(0.0f, 2.0f, 0.0f), 1e-6f);
    CHECK_NEAR(shown, glm::vec3(1.0f, 2.0f, 0.0f), 1e-6f);
    CHECK(scene.get<Transform>(hat).position == placed);
    CHECK(scene.get<Transform>(sword).position == aside);
    CHECK(scene.get<Transform>(torch).position == aside);
}

TEST("poseAtRest stands a scene as the systems do while time stands still: a rig, what hangs from its bones, and a rig below it") {
    World world;
    Scene& scene = world.scene;
    const SkeletonHandle rig = addRig(world.resources);
    const EntityId walker = addCharacter(scene, rig, addTurn(world.resources, "test:turn", 30.0f, 90.0f), {5.0f, 0.0f, 0.0f});
    const EntityId skin = scene.createEntity();
    const EntityId bow = addCharacter(scene, rig, {});
    const EntityId hat = scene.createEntity();
    scene.add(skin, Transform{});
    scene.add(hat, Transform{});
    BoneSocket socket;
    socket.bone            = "lower";
    socket.offset.position = {0.0f, 0.5f, 0.0f};
    scene.add(hat, socket);
    HierarchyOperations::setParent(scene, skin, walker);
    HierarchyOperations::setParent(scene, bow, skin);
    HierarchyOperations::setParent(scene, hat, walker);

    SkeletalAnimationSystem rigs;
    BoneSocketSystem        sockets;
    world.clock.setPaused(true);
    rigs.update(world);
    sockets.update(world);
    const Transform worn = scene.get<Transform>(hat);
    scene.get<Transform>(hat) = {};

    PoseBuffer rest;
    poseAtRest(scene, world.resources, rest);
    CHECK_NEAR(placeOf(boneIn(&rest, walker, LOWER)), lowerAt(30.0f), 1e-5f);
    CHECK_NEAR(placeOf(boneIn(&rest, bow, LOWER)), lowerAt(0.0f), 1e-5f);
    for (const EntityId posed : {walker, skin, bow, hat}) {
        for (const int32_t bone : {ROOT, UPPER, LOWER}) {
            CHECK(boneIn(&rest, posed, bone) == boneIn(world.poses, posed, bone));
        }
    }
    CHECK_NEAR(worn.position, lowerAt(30.0f) + aboutZ(30.0f) * glm::vec3(0.0f, 0.5f, 0.0f), 1e-5f);
    CHECK(scene.get<Transform>(hat).position == worn.position);
    CHECK(scene.get<Transform>(hat).rotation == worn.rotation);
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

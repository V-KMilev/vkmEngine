// A ragdoll that takes over a rig.

#include <vector>

#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/physics_settings.h"
#include "resource/resource_manager.h"
#include "system/physics/authoring/ragdoll_build.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/rig.h"
#include "harness/watch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("an active ragdoll's bodies drive the pose the skin draws") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const SkeletonHandle rig = addRig(game.resources());
    const EntityId walker    = addCharacter(
        scene,
        rig,
        addTurn(game.resources(), "test:turn", 0.0f, 90.0f),
        {0.0f, 3.0f, 0.0f}
    );
    REQUIRE(buildRagdoll(scene, walker, game.resources().get(rig)) == 2);
    scene.get<Ragdoll>(walker).active = true;

    Watch& seen = watch(game);
    game.run(120);

    // On the floor, and not where the clip would hold it.
    const glm::mat4 rigWorld = scene.get<WorldTransform>(walker).model;
    for (const RagdollBone& bone : scene.get<Ragdoll>(walker).bones) {
        const glm::mat4 drawn = rigWorld * boneIn(seen.frame().poses, walker, bone.bone);
        const glm::mat4 held  = scene.get<WorldTransform>(bone.body).model * bone.bodyFromBone;
        CHECK_NEAR(placeOf(drawn), placeOf(held), 1e-3f);
        CHECK(placeOf(drawn).y < 1.0f);
    }
}

TEST("a ragdoll whose character is scaled to zero or nearly so for a while keeps a pose, and is where it was once the character has its size again, switched on before or meanwhile") {
    for (const int start : {5, 15}) for (const float least : {0.0f, 1e-4f}) {
        Game game;
        Scene& scene = game.scene();
        // Nothing moves it, so any other place is a lost one.
        scene.physics().gravity = glm::vec3(0.0f);
        const SkeletonHandle rig = addRig(game.resources());
        const EntityId walker    = addCharacter(scene, rig, {}, {0.0f, 3.0f, 0.0f});
        REQUIRE(buildRagdoll(scene, walker, game.resources().get(rig)) == 2);

        Watch& seen = watch(game);
        const auto upper = [&] { return placeOf(boneIn(seen.frame().poses, walker, UPPER)); };
        glm::vec3 before(0.0f);
        bool posed = true;
        game.run(22, [&](int frame) {
            if (frame == start) scene.get<Ragdoll>(walker).active = true;
            if (frame == 10) {
                before = upper();
                scene.get<Transform>(walker).scale = glm::vec3(least);
            }
            if (frame > 10) posed = posed && !glm::any(glm::isnan(upper()));
            if (frame == 20) scene.get<Transform>(walker).scale = glm::vec3(1.0f);
        });
        CHECK(posed);
        CHECK_NEAR(before, glm::vec3(0.0f, 1.0f, 0.0f), 1e-2f);
        CHECK_NEAR(upper(), before, 1e-3f);
    }
}

TEST("a ragdoll whose character shrinks away, by its own size or by its parent's, is drawn in its place until its bodies wait, and then shrinks with the character") {
    for (const bool byParent : {false, true}) {
        Game game;
        Scene& scene = game.scene();
        scene.physics().gravity = glm::vec3(0.0f);
        const SkeletonHandle rig = addRig(game.resources());
        // Far out, where a place in the world is rounded more.
        const EntityId walker = addCharacter(scene, rig, {}, {37.3f, 3.0f, 81.7f});
        const EntityId ship   = scene.createEntity();
        scene.add(ship, Transform{});
        HierarchyOperations::setParent(scene, walker, ship);
        REQUIRE(buildRagdoll(scene, walker, game.resources().get(rig)) == 2);
        scene.get<Ragdoll>(walker).active = true;

        Watch& seen = watch(game);
        glm::vec3 before(0.0f);
        float size = 1.0f;
        int shown  = 0;
        int gone   = 0;
        game.run(120, [&](int frame) {
            const glm::mat4 bone  = boneIn(seen.frame().poses, walker, UPPER);
            const glm::vec3 drawn = placeOf(HierarchyOperations::computeWorldMatrix(scene, walker) * bone);
            if (frame == 5) before = drawn;
            if (frame < 5) return;
            const bool waits = HierarchyOperations::isFlattened(scene, walker);
            if (waits) {
                // Seen from the character it has its own size, and is no farther than the ship.
                CHECK_NEAR(glm::length(glm::vec3(bone[0])), 1.0f, 1e-3f);
                CHECK(glm::length(placeOf(bone)) < glm::length(before) + 1.0f);
            } else {
                CHECK_NEAR(drawn, before, 1e-3f);
            }
            ++(waits ? gone : shown);
            size *= 0.7f;
            scene.get<Transform>(byParent ? ship : walker).scale = glm::vec3(size);
        });
        CHECK(shown > 10);
        CHECK(gone > 10);
    }
}

TEST("a second rig below a character that falls, such as a bow in its hand, plays on by its own clip") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const SkeletonHandle rig = addRig(game.resources());
    const EntityId walker = addCharacter(scene, rig, {}, {0.0f, 3.0f, 0.0f});
    const EntityId bow    = addCharacter(scene, rig, addLean(game.resources(), "test:lean", 0.5f));
    HierarchyOperations::setParent(scene, bow, walker);
    REQUIRE(buildRagdoll(scene, walker, game.resources().get(rig)) == 2);
    scene.get<Ragdoll>(walker).active = true;

    Watch& seen = watch(game);
    game.run(60);

    // The character has fallen below its rig, which stays where it was.
    CHECK(placeOf(boneIn(seen.frame().poses, walker, UPPER)).y < 0.0f);
    CHECK_NEAR(placeOf(boneIn(seen.frame().poses, bow, UPPER)), glm::vec3(0.5f, 1.0f, 0.0f), 1e-4f);
}

TEST("a ragdoll takes a scaled character over in the pose and the size that its clip gave it") {
    Game game;
    Scene& scene = game.scene();
    const SkeletonHandle rig = addRig(game.resources());
    // The clip turns the bone about its joint, because a joint that it opened would close within the tick.
    const EntityId walker = addCharacter(
        scene,
        rig,
        addTurn(game.resources(), "test:bent", 30.0f, 30.0f),
        {0.0f, 9.0f, 0.0f}
    );
    scene.get<Transform>(walker).scale = glm::vec3(1.5f);
    REQUIRE(buildRagdoll(scene, walker, game.resources().get(rig)) == 2);

    Watch& seen = watch(game);
    std::vector<glm::mat4> held;
    game.run(3, [&](int frame) {
        for (const auto bone : {ROOT, UPPER, LOWER}) {
            const glm::mat4 now = boneIn(seen.frame().poses, walker, bone);
            if (frame == 2) held.push_back(now);
            if (frame < 3) continue;
            // It has fallen for a tick.
            for (int axis = 0; axis < 4; ++axis) CHECK_NEAR(glm::vec3(now[axis]), glm::vec3(held[bone][axis]), 0.01f);
        }
        if (frame == 2) scene.get<Ragdoll>(walker).active = true;
    });
}

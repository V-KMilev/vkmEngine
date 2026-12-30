// Bodies built in the shape of a rig, which follow its clip until they are let go.

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_physics/joint.h"
#include "vkm_physics/part.h"

#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "resource/resource_manager.h"
#include "system/physics/authoring/ragdoll_build.h"
#include "system/physics/query.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/rig.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

struct Placed {
    std::string name;
    std::string parent;  ///< Empty for the root.
    glm::vec3   from;    ///< The offset from the parent, in meters.
};

// Builds a rig from bones that list parents first.
SkeletonHandle addPlaced(
    ResourceManager& resources,
    const std::vector<Placed>& placed,
    const std::string& name
) {
    SkeletonAsset rig;
    std::vector<glm::vec3> at;
    for (const Placed& bone : placed) {
        const int32_t parent = bone.parent.empty() ? -1 : rig.indexOf("rig:" + bone.parent);
        rig.bones.push_back({"rig:" + bone.name, parent});
        BonePose pose;
        pose.position = bone.from;
        rig.bindPose.push_back(pose);
        at.push_back(bone.from + (parent >= 0 ? at[parent] : glm::vec3(0.0f)));
        rig.inverseBind.push_back(glm::translate(glm::mat4(1.0f), -at.back()));
    }
    return resources.add(std::move(rig), name);
}

// A person's bones, named as a common rigging service names them. The hands are too short to get a body.
std::vector<Placed> personBones(const std::string& shouldersOn = "Spine2") {
    std::vector<Placed> placed = {
        {"Hips", "", {0.0f, 1.0f, 0.0f}},
        {"Spine", "Hips", {0.0f, 0.1f, 0.0f}},
        {"Spine1", "Spine", {0.0f, 0.12f, 0.0f}},
        {"Spine2", "Spine1", {0.0f, 0.14f, 0.0f}},
        {"Neck", "Spine2", {0.0f, 0.15f, 0.0f}},
        {"Head", "Neck", {0.0f, 0.1f, 0.0f}},
        {"HeadTop_End", "Head", {0.0f, 0.2f, 0.0f}},
    };
    for (const std::string side : {"Left", "Right"}) {
        const float out = side == "Left" ? 1.0f : -1.0f;
        placed.push_back({side + "Shoulder", shouldersOn, {0.06f * out, 0.1f, 0.0f}});
        placed.push_back({side + "Arm", side + "Shoulder", {0.12f * out, 0.0f, 0.0f}});
        placed.push_back({side + "ForeArm", side + "Arm", {0.28f * out, 0.0f, 0.0f}});
        placed.push_back({side + "Hand", side + "ForeArm", {0.26f * out, 0.0f, 0.0f}});
        placed.push_back({side + "HandIndex1", side + "Hand", {0.04f * out, 0.0f, 0.0f}});
        placed.push_back({side + "UpLeg", "Hips", {0.09f * out, -0.06f, 0.0f}});
        placed.push_back({side + "Leg", side + "UpLeg", {0.0f, -0.44f, 0.0f}});
        placed.push_back({side + "Foot", side + "Leg", {0.0f, -0.42f, 0.0f}});
        placed.push_back({side + "ToeBase", side + "Foot", {0.0f, -0.07f, 0.12f}});
        placed.push_back({side + "Toe_End", side + "ToeBase", {0.0f, 0.0f, 0.07f}});
    }
    return placed;
}

SkeletonHandle addPerson(ResourceManager& resources) {
    return addPlaced(resources, personBones(), "test:person");
}

// The same person as Blender's Rigify names its deform bones: the spine, neck and head are all "spine", and the pelvis has a bone on each side.
std::vector<Placed> rigifyBones() {
    std::vector<Placed> placed = {
        {"DEF-spine", "", {0.0f, 1.0f, 0.0f}},
        {"DEF-spine.001", "DEF-spine", {0.0f, 0.1f, 0.0f}},
        {"DEF-spine.002", "DEF-spine.001", {0.0f, 0.12f, 0.0f}},
        {"DEF-spine.003", "DEF-spine.002", {0.0f, 0.14f, 0.0f}},
        {"DEF-spine.004", "DEF-spine.003", {0.0f, 0.15f, 0.0f}},
        {"DEF-spine.005", "DEF-spine.004", {0.0f, 0.07f, 0.0f}},
        {"DEF-spine.006", "DEF-spine.005", {0.0f, 0.07f, 0.0f}},
        {"DEF-spine.006_end", "DEF-spine.006", {0.0f, 0.2f, 0.0f}},
    };
    for (const std::string side : {"L", "R"}) {
        const float out = side == "L" ? 1.0f : -1.0f;
        placed.push_back({"DEF-shoulder." + side, "DEF-spine.003", {0.06f * out, 0.1f, 0.0f}});
        placed.push_back({"DEF-upper_arm." + side, "DEF-shoulder." + side, {0.12f * out, 0.0f, 0.0f}});
        placed.push_back({"DEF-forearm." + side, "DEF-upper_arm." + side, {0.28f * out, 0.0f, 0.0f}});
        placed.push_back({"DEF-hand." + side, "DEF-forearm." + side, {0.26f * out, 0.0f, 0.0f}});
        placed.push_back({"DEF-hand_end." + side, "DEF-hand." + side, {0.08f * out, 0.0f, 0.0f}});
        placed.push_back({"DEF-pelvis." + side, "DEF-spine", {0.08f * out, 0.0f, 0.06f}});
        placed.push_back({"DEF-pelvis_end." + side, "DEF-pelvis." + side, {0.08f * out, -0.05f, 0.08f}});
        placed.push_back({"DEF-thigh." + side, "DEF-spine", {0.09f * out, -0.06f, 0.0f}});
        placed.push_back({"DEF-shin." + side, "DEF-thigh." + side, {0.0f, -0.44f, 0.0f}});
        placed.push_back({"DEF-foot." + side, "DEF-shin." + side, {0.0f, -0.42f, 0.0f}});
        placed.push_back({"DEF-toe." + side, "DEF-foot." + side, {0.0f, -0.07f, 0.12f}});
        placed.push_back({"DEF-toe_end." + side, "DEF-toe." + side, {0.0f, 0.0f, 0.07f}});
    }
    return placed;
}

std::pair<float, float> letGo(Game& game, Ragdoll& doll) {
    Scene& scene = game.scene();
    doll.active = true;
    game.run(240);

    float apart = 0.0f, highest = 0.0f;
    for (const RagdollBone& limb : doll.bones) {
        const glm::mat4 self = HierarchyOperations::computeWorldMatrix(scene, limb.body);
        highest = std::max(highest, self[3].y);
        const Joint* joint = scene.tryGet<Joint>(limb.body);
        if (!joint) continue;
        const glm::mat4 other = HierarchyOperations::computeWorldMatrix(scene, joint->connected);
        const glm::vec3 here  = glm::vec3(self * glm::vec4(joint->anchor, 1.0f));
        const glm::vec3 there = glm::vec3(other * glm::vec4(joint->connectedAnchor, 1.0f));
        apart = std::max(apart, glm::length(here - there));
    }
    return {apart, highest};
}

float massOf(const Scene& scene, const Ragdoll& ragdoll, const SkeletonAsset& rig, const char* name) {
    const int32_t bone = rig.indexOf(std::string("rig:") + name);
    for (const RagdollBone& limb : ragdoll.bones) {
        if (limb.bone == bone) return scene.get<Rigidbody>(limb.body).mass;
    }
    return 0.0f;
}

} // namespace

TEST("buildRagdoll makes a body per bone, which follows the clip while inactive and falls once active") {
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
    scene.get<Animator>(walker).looping = false;

    // root and upper each reach a meter to their child. lower is a tip, so it has no length.
    REQUIRE(buildRagdoll(scene, walker, game.resources().get(rig)) == 2);
    Ragdoll& doll = scene.get<Ragdoll>(walker);
    REQUIRE(doll.bones.size() == 2);
    CHECK(doll.bones[0].bone == ROOT);
    CHECK(doll.bones[1].bone == UPPER);
    for (const RagdollBone& bone : doll.bones) {
        REQUIRE(scene.has<Collider>(bone.body));
        CHECK(scene.get<Collider>(bone.body).parts.at(0).shape == ColliderShape::Capsule);
        CHECK(scene.has<Rigidbody>(bone.body));
    }
    const EntityId upper = doll.bones[1].body;
    const auto centerOf  = [&](EntityId id) { return glm::vec3(scene.get<WorldTransform>(id).model[3]); };
    // The middle of the body from upper's head to lower's.
    const auto spanning = [](float degrees) {
        return glm::vec3(
            0.0f,
            3.0f,
            0.0f
        ) + glm::vec3(0.0f, 1.0f, 0.0f) + aboutZ(degrees) * glm::vec3(0.0f, 0.5f, 0.0f);
    };

    glm::vec3 turning(0.0f), ended(0.0f), spin(0.0f);
    bool hitbox = false;
    game.run(240, [&](int frame) {
        if (frame == 30) {
            turning = centerOf(upper);
            hitbox  = isPosedByAnimation(scene, upper);
            spin    = scene.get<Rigidbody>(upper).angularVelocity;
        }
        // The clip ended half a second ago.
        if (frame == 90) {
            ended       = centerOf(upper);
            doll.active = true;
        }
    });

    CHECK_NEAR(turning, spanning(45.0f), 1e-3f);
    CHECK(hitbox);
    // At the clip's speed of 90 degrees a second.
    CHECK_NEAR(spin, glm::vec3(0.0f, 0.0f, glm::half_pi<float>()), 1e-3f);
    CHECK_NEAR(ended, spanning(90.0f), 1e-3f);
    CHECK(!isPosedByAnimation(scene, upper));
    for (const RagdollBone& bone : doll.bones) CHECK(centerOf(bone.body).y < 0.6f);
}

TEST("a ray hits a character's bone where its clip holds it, and one that ignores the character passes the bone") {
    Game game;
    Scene& scene = game.scene();
    const SkeletonHandle rig = addRig(game.resources());
    const EntityId walker = addCharacter(
        scene,
        rig,
        addTurn(game.resources(), "test:turned", 90.0f, 90.0f),
        {0.0f, 3.0f, 0.0f}
    );
    REQUIRE(buildRagdoll(scene, walker, game.resources().get(rig)) == 2);

    std::optional<RayHit> hit, passed;
    game.run(10, [&](int frame) {
        if (frame < 10) return;
        // Down on the middle of upper, which lies along -X. Without the clip it would stand at x = 0.
        const glm::vec3 above(-0.5f, 6.0f, 0.0f);
        const glm::vec3 down(0.0f, -1.0f, 0.0f);
        hit = raycast(scene, above, down, 10.0f);
        QueryFilter filter;
        filter.ignore = walker;
        passed        = raycast(scene, above, down, 10.0f, filter);
    });

    REQUIRE(hit.has_value());
    CHECK(hit->entity == scene.get<Ragdoll>(walker).bones[1].body);
    CHECK(!passed.has_value());
}

TEST("a character whose ragdoll falls is met at its bones alone, and stands solid again once the ragdoll stops") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const SkeletonHandle rig = addPerson(game.resources());
    const EntityId person    = addCharacter(scene, rig, {}, {0.0f, 0.05f, 0.0f});
    Collider shape;
    shape.parts             = {capsule(0.3f, 0.6f)};
    shape.parts[0].center.y = 0.9f;
    scene.add(person, shape);
    Rigidbody body;
    body.mass = 70.0f;
    scene.add(person, body);
    scene.add(person, CharacterController{});
    REQUIRE(buildRagdoll(scene, person, game.resources().get(rig)) == 20);

    // A ray at its chest, and a ball thrown along it: as it stands, once it lies, and as it stands again.
    constexpr int FALLS  = 100;
    constexpr int STANDS = 400;
    const glm::vec3 from(-3.0f, 1.5f, 0.0f);
    std::vector<bool> seen, stopped;
    EntityId ball;
    game.run(500, [&](int frame) {
        if (frame == 30 || frame == 300 || frame == STANDS + 5) {
            seen.push_back(raycast(scene, from, {1.0f, 0.0f, 0.0f}, 6.0f).has_value());
            ball = addBody(scene, from, capsule(0.1f, 0.0f));
            bodyOf(scene, ball).gravityScale   = 0.0f;
            bodyOf(scene, ball).linearVelocity = {12.0f, 0.0f, 0.0f};
        }
        if (frame == 90 || frame == 360 || frame == STANDS + 65) {
            stopped.push_back(positionOf(scene, ball).x < 0.0f);
            scene.destroyEntity(ball);
        }
        if (frame == FALLS)  scene.get<Ragdoll>(person).active = true;
        if (frame == STANDS) scene.get<Ragdoll>(person).active = false;
    });
    CHECK(seen == std::vector<bool>({true, false, true}));
    CHECK(stopped == seen);
}

TEST("a ragdoll is weighed as a person is, by de Leva's segments, each split by volume among its bones and a hand too short for a body carried by its forearm, and let go it falls and lies held together") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const SkeletonHandle rig = addPerson(game.resources());
    const EntityId person = addCharacter(scene, rig, {}, {0.0f, 0.05f, 0.0f});
    const SkeletonAsset& bones = game.resources().get(rig);

    REQUIRE(buildRagdoll(scene, person, bones) == 20);
    Ragdoll& doll = scene.get<Ragdoll>(person);
    const auto mass = [&](const char* name) { return massOf(scene, doll, bones, name); };
    // A percentage of 70 kg.
    const auto share = [](float percent) { return 70.0f * percent / 100.0f; };

    float total = 0.0f;
    for (const RagdollBone& limb : doll.bones) total += scene.get<Rigidbody>(limb.body).mass;
    CHECK_NEAR(total, 70.0f, 1e-3f);
    CHECK_NEAR(mass("Hips"), share(11.17f), 1e-4f);
    CHECK_NEAR(mass("Spine") + mass("Spine1"), share(16.33f), 1e-4f);
    CHECK_NEAR(mass("Spine2") + mass("LeftShoulder") + mass("RightShoulder"), share(15.96f), 1e-4f);
    CHECK_NEAR(mass("Neck") + mass("Head"), share(6.94f), 1e-4f);
    for (const std::string side : {"Left", "Right"}) {
        CHECK_NEAR(mass((side + "Arm").c_str()), share(2.71f), 1e-4f);
        CHECK_NEAR(mass((side + "ForeArm").c_str()), share(1.62f + 0.61f), 1e-4f);
        CHECK_NEAR(mass((side + "UpLeg").c_str()), share(14.16f), 1e-4f);
        CHECK_NEAR(mass((side + "Leg").c_str()), share(4.33f), 1e-4f);
        CHECK_NEAR(mass((side + "Foot").c_str()) + mass((side + "ToeBase").c_str()), share(1.37f), 1e-4f);
    }
    // Within a segment the mass is split by volume.
    CHECK(mass("Head") > mass("Neck"));

    const auto [apart, highest] = letGo(game, doll);
    CHECK(apart < 0.01f);
    CHECK(highest < 0.5f);
}

TEST("a ragdoll's head and trunk take their share once, however many runs of bones reach them") {
    Game game;
    Scene& scene = game.scene();
    // Each shoulder starts a run of upper trunk bones beside the bone that the neck hangs from.
    const SkeletonHandle rig = addPlaced(game.resources(), personBones("Spine1"), "test:person");
    const EntityId person = addCharacter(scene, rig, {}, {0.0f, 0.05f, 0.0f});
    const SkeletonAsset& bones = game.resources().get(rig);

    REQUIRE(buildRagdoll(scene, person, bones) == 20);
    const Ragdoll& doll = scene.get<Ragdoll>(person);
    const auto mass  = [&](const char* name) { return massOf(scene, doll, bones, name); };
    const auto share = [](float percent) { return 70.0f * percent / 100.0f; };
    CHECK_NEAR(mass("Spine2") + mass("LeftShoulder") + mass("RightShoulder"), share(15.96f), 1e-4f);
    CHECK_NEAR(mass("Hips"), share(11.17f), 1e-4f);
    CHECK(countInLog("weighed by their volumes") == 0);
}

TEST("a person rig with one spine bone is weighed as a person, the middle trunk's share given to the trunk's other two parts") {
    Game game;
    Scene& scene = game.scene();
    // The spine is one bone, with the neck and the shoulders on it.
    std::vector<Placed> placed;
    for (Placed bone : personBones("Spine")) {
        if (bone.name == "Spine1" || bone.name == "Spine2") continue;
        if (bone.name == "Neck") bone.from.y += 0.26f;
        if (bone.parent == "Spine2") bone.parent = "Spine";
        placed.push_back(bone);
    }
    const SkeletonHandle rig = addPlaced(game.resources(), placed, "test:person");
    const EntityId person = addCharacter(scene, rig, {}, {0.0f, 0.05f, 0.0f});
    const SkeletonAsset& bones = game.resources().get(rig);

    REQUIRE(buildRagdoll(scene, person, bones) > 0);
    const Ragdoll& doll = scene.get<Ragdoll>(person);
    const auto mass  = [&](const char* name) { return massOf(scene, doll, bones, name); };
    const auto share = [](float percent) { return 70.0f * percent / 100.0f; };
    // The trunk's 43.46 percent is split between its upper part, 15.96, and its lower part, 11.17.
    const float trunk = (15.96f + 16.33f + 11.17f) / (15.96f + 11.17f);
    CHECK_NEAR(mass("Hips"), share(11.17f * trunk), 1e-4f);
    CHECK_NEAR(mass("Spine") + mass("LeftShoulder") + mass("RightShoulder"), share(15.96f * trunk), 1e-4f);
    CHECK(countInLog("weighed by their volumes") == 0);
}

TEST("a rig that is no person, by its names or as it is told, is weighed by its bones' volumes and lies held together") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const SkeletonHandle rig = addPlaced(game.resources(), rigifyBones(), "test:rigify");
    const EntityId person = addCharacter(scene, rig, {}, {0.0f, 0.05f, 0.0f});
    const SkeletonAsset& bones = game.resources().get(rig);

    REQUIRE(buildRagdoll(scene, person, bones) > 0);
    CHECK(countInLog("named as the common humanoid rigs name the head") == 1);
    Ragdoll& doll = scene.get<Ragdoll>(person);
    // A capsule's thickness is a share of its length, so by volume a thigh compares to its shin as the cube of their lengths.
    const auto mass   = [&](const char* name) { return massOf(scene, doll, bones, name); };
    const float cubed = std::pow(0.44f / 0.42f, 3.0f);
    CHECK_NEAR(mass("DEF-thigh.L") / mass("DEF-shin.L"), cubed, 1e-4f);
    // The root is a tenth of a meter long, so its mass is raised to 1 / MAX_JOINT_LOAD of the thigh's.
    CHECK_NEAR(mass("DEF-spine"), mass("DEF-thigh.L") / Physics::MAX_JOINT_LOAD, 1e-4f);

    const auto [apart, highest] = letGo(game, doll);
    CHECK(apart < 0.01f);
    CHECK(highest < 0.5f);

    // Its names place no arms, as a four-legged rig's do not. The root's, which Blender gives, only holds the word.
    std::vector<Placed> armless;
    for (Placed bone : personBones()) {
        if (bone.name == "Hips") bone.name = "Armature";
        if (bone.parent == "Hips") bone.parent = "Armature";
        const bool arm = bone.name.find("Arm") != std::string::npos || bone.name.find("Hand") != std::string::npos;
        if (!arm) armless.push_back(bone);
    }
    const SkeletonHandle beast = addPlaced(game.resources(), armless, "test:beast");
    REQUIRE(buildRagdoll(scene, addCharacter(scene, beast, {}, glm::vec3(0.0f)), game.resources().get(beast)) > 0);
    CHECK(countInLog("named as the common humanoid rigs name the arms") == 1);

    RagdollSettings creature;
    creature.weighing = RagdollWeighing::Volume;
    const SkeletonHandle named = addPerson(game.resources());
    const EntityId asked = addCharacter(scene, named, {}, glm::vec3(0.0f));
    const SkeletonAsset& its = game.resources().get(named);
    REQUIRE(buildRagdoll(scene, asked, its, creature) > 0);
    const Ragdoll& weighed = scene.get<Ragdoll>(asked);
    CHECK_NEAR(massOf(scene, weighed, its, "LeftUpLeg") / massOf(scene, weighed, its, "LeftLeg"), cubed, 1e-4f);
    CHECK(countInLog("named as the common humanoid rigs name") == 2);
}

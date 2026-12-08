#pragma once

// A rig of three bones in a line up +Y, each a meter above its parent, and its clips.

#include <cmath>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "core/frame/pose_buffer.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Test {

inline constexpr const char* RIG = "test:rig";

enum Bone : int32_t { ROOT = 0, UPPER = 1, LOWER = 2 };

/// Adds the rig: root, upper and lower.
inline Engine::SkeletonHandle addRig(Engine::ResourceManager& resources) {
    Engine::SkeletonAsset rig;
    rig.bones = {{"root", -1}, {"upper", ROOT}, {"lower", UPPER}};
    rig.bindPose.resize(3);
    rig.bindPose[UPPER].position = {0.0f, 1.0f, 0.0f};
    rig.bindPose[LOWER].position = {0.0f, 1.0f, 0.0f};
    for (const float up : {0.0f, 1.0f, 2.0f}) {
        rig.inverseBind.push_back(glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -up, 0.0f)));
    }
    return resources.add(std::move(rig), RIG);
}

inline glm::quat aboutZ(float degrees) { return glm::angleAxis(
    glm::radians(degrees),
    glm::vec3(0.0f, 0.0f, 1.0f)
); }

/// A clip of @p seconds with no keys.
inline Engine::AnimationClipAsset emptyClip(float seconds) {
    Engine::AnimationClipAsset clip;
    clip.skeleton = RIG;
    clip.duration = seconds;
    clip.bones.resize(3);
    return clip;
}

/// Adds a clip that turns upper about Z from @p from to @p to degrees over @p seconds.
inline Engine::AnimationClipHandle addTurn(
    Engine::ResourceManager& resources,
    const std::string& name,
    float from,
    float to,
    float seconds = 1.0f
) {
    Engine::AnimationClipAsset clip = emptyClip(seconds);
    clip.rotationTimes         = {0.0f, seconds};
    clip.rotations             = {aboutZ(from), aboutZ(to)};
    clip.bones[UPPER].rotation = {0, 2};
    return resources.add(std::move(clip), name);
}

/// Adds a clip that holds upper @p across meters along X from its bind pose.
inline Engine::AnimationClipHandle addLean(
    Engine::ResourceManager& resources,
    const std::string& name,
    float across
) {
    Engine::AnimationClipAsset clip = emptyClip(1.0f);
    clip.positionTimes         = {0.0f};
    clip.positions             = {glm::vec3(across, 1.0f, 0.0f)};
    clip.bones[UPPER].position = {0, 1};
    return resources.add(std::move(clip), name);
}

/// Adds an entity at @p at with an Animator that plays @p clip.
inline Engine::EntityId addCharacter(
    Engine::Scene& scene,
    Engine::SkeletonHandle rig,
    Engine::AnimationClipHandle clip,
    const glm::vec3& at = glm::vec3(0.0f)
) {
    const Engine::EntityId id = scene.createEntity();
    Engine::Transform pose;
    pose.position = at;
    scene.add(id, pose);
    Engine::Animator animator;
    animator.skeleton = rig;
    animator.clip     = clip;
    scene.add(id, animator);
    return id;
}

/**
 * @brief The matrix of @p bone in the rig's space.
 *
 * All NaN when the character has no pose.
 */
inline glm::mat4 boneIn(const Engine::PoseBuffer* poses, Engine::EntityId character, int32_t bone) {
    const Engine::PoseSlice* slice = poses ? poses->sliceOf(character) : nullptr;
    if (!slice || bone >= static_cast<int32_t>(slice->count)) return glm::mat4(std::nanf(""));
    return poses->global()[slice->first + static_cast<uint32_t>(bone)];
}

inline glm::vec3 placeOf(const glm::mat4& m) { return glm::vec3(m[3]); }

/// Adds a static slab, 40 m across, with its top at height 0.
inline Engine::EntityId addFloor(Engine::Scene& scene) {
    const Engine::EntityId id = scene.createEntity();
    Engine::Transform pose;
    pose.position = {0.0f, -0.5f, 0.0f};
    scene.add(id, pose);
    Engine::Rigidbody body;
    body.motion = Physics::Motion::Static;
    scene.add(id, body);
    Engine::ColliderPart slab;
    slab.shape       = Engine::ColliderShape::Box;
    slab.halfExtents = {20.0f, 0.5f, 20.0f};
    Engine::Collider collider;
    collider.parts = {slab};
    scene.add(id, collider);
    return id;
}

} // namespace Vkm::Test

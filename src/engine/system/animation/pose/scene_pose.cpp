#include "system/animation/pose/scene_pose.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/frame/pose_buffer.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/resource_manager.h"
#include "system/animation/pose/clip_pose.h"

namespace Vkm::Engine {

namespace {

void mapRig(const Scene& scene, EntityId rig, uint32_t slice, PoseBuffer& poses) {
    std::vector<EntityId> pending = {rig};
    for (size_t i = 0; i < pending.size(); ++i) {
        poses.mapEntity(pending[i], slice);
        HierarchyOperations::forEachChild(scene, pending[i], [&](EntityId child) {
            // A rig below this one has its own slice.
            if (!scene.has<Animator>(child)) pending.push_back(child);
        });
    }
}

const glm::mat4* poseOfBone(
    const Scene& scene,
    const ResourceManager& resources,
    const PoseBuffer& poses,
    EntityId rig,
    const std::string& name
) {
    const Animator*  animator = scene.tryGet<Animator>(rig);
    const PoseSlice* slice    = animator ? poses.sliceOf(rig) : nullptr;
    if (!slice || name.empty()) return nullptr;
    const int32_t bone = resources.get(animator->skeleton).indexOf(name);
    return bone < 0 ? nullptr : &poses.global()[slice->first + static_cast<uint32_t>(bone)];
}

} // namespace

Transform placeOnBone(const BoneSocket& socket, const glm::mat4& bone) {
    return Transform::fromModelMatrix(bone * Transform::computeModelMatrix(socket.offset));
}

void poseAtRest(Scene& scene, const ResourceManager& resources, PoseBuffer& poses) {
    poses.clear();
    scene.forEach<Animator>([&](EntityId rig, const Animator& animator) {
        const SkeletonAsset* skeleton = resources.tryGet(animator.skeleton);
        if (!skeleton || skeleton->bones.empty()) return;
        const AnimationClipAsset* clip = resources.tryGet(animator.clip);
        if (clip && !clipFitsRig(*clip, *skeleton)) clip = nullptr;
        const uint32_t slice = poses.addSlice(static_cast<uint32_t>(skeleton->bones.size()));
        composePose(*skeleton, samplePose(animator, clip, nullptr, 0.0f), poses.writeTo(slice));
        mapRig(scene, rig, slice, poses);
    });
    scene.forEach<BoneSocket>([&](EntityId entity, const BoneSocket& socket) {
        const EntityId rig    = HierarchyOperations::parentOf(scene, entity);
        const glm::mat4* bone = poseOfBone(scene, resources, poses, rig, socket.bone);
        Transform* placed     = scene.tryGet<Transform>(entity);
        if (bone && placed) *placed = placeOnBone(socket, *bone);
    });
}

} // namespace Vkm::Engine

#define VKM_LOG_CATEGORY "ANIM"

#include "system/animation/bone_socket_system.h"

#include <cstdint>

#include <glm/glm.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

#include "base/profiler.h"
#include "ecs/scene.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/resource_manager.h"
#include "core/frame/pose_buffer.h"

namespace Vkm::Engine {

namespace {

const char* nameOf(const Scene& scene, EntityId entity) {
    const Name* name = scene.tryGet<Name>(entity);
    return name ? name->value : "<unnamed>";
}

} // namespace

void BoneSocketSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("BoneSocketSystem::fixed");
    place(ctx);
}

void BoneSocketSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("BoneSocketSystem");
    place(ctx);
}

void BoneSocketSystem::place(FrameContext& ctx) {
    placeSockets(ctx);

    m_noTransform.endPass();
    m_unrooted.endPass();
    m_noSkeleton.endPass();
    m_bonelessSkeleton.endPass();
    m_noBone.endPass();
}

void BoneSocketSystem::placeSockets(FrameContext& ctx) {
    Scene& scene = ctx.scene;

    auto* sockets = scene.storage<BoneSocket>();
    if (!sockets || sockets->size() == 0) return;

    VKM_ASSERT(ctx.poses, "bone sockets placed with no pose published: SkeletalAnimationSystem runs first");

    const auto count = static_cast<uint32_t>(sockets->size());
    for (uint32_t i = 0; i < count; ++i) {
        const BoneSocket& socket = sockets->dataAt(i);
        const EntityId    entity = scene.liveAt(sockets->keyAt(i));

        Transform* placed = scene.tryGet<Transform>(entity);
        if (!placed) {
            if (m_noTransform.report()) {
                LOG_WARNING("Bone socket '%s' has no Transform to place", nameOf(scene, entity));
            }
            continue;
        }
        if (const glm::mat4* bone = bonePose(ctx, entity, socket)) {
            *placed = Transform::fromModelMatrix(*bone * Transform::computeModelMatrix(socket.offset));
        }
    }
}

const glm::mat4* BoneSocketSystem::bonePose(
    const FrameContext& ctx,
    EntityId entity,
    const BoneSocket& socket
) {
    // The socket must be a direct child of the rig, as the bone's pose is relative to the rig.
    const Hierarchy* link = ctx.scene.tryGet<Hierarchy>(entity);
    const EntityId   rig  = link ? link->parent() : EntityId{};

    const SkeletonAsset* skeleton = rigSkeleton(ctx, entity, rig);
    if (!skeleton) return nullptr;

    // A rig spawned outside a tick has no pose until the next one.
    const PoseSlice* slice = ctx.poses->sliceOf(rig);
    if (!slice) return nullptr;

    const int32_t index = socket.bone.empty() ? -1 : skeleton->indexOf(socket.bone);
    if (index >= 0 && static_cast<uint32_t>(index) < slice->count) {
        return &ctx.poses->global()[slice->first + static_cast<uint32_t>(index)];
    }
    if (!m_noBone.report()) return nullptr;
    if (socket.bone.empty()) {
        LOG_WARNING("Bone socket '%s' names no bone - it stays where it is", nameOf(ctx.scene, entity));
    } else {
        LOG_WARNING(
            "Bone socket '%s' names bone '%s', which rig '%s' does not "
            "have - it stays where it is",
            nameOf(ctx.scene, entity),
            socket.bone.c_str(),
            skeleton->name().c_str()
        );
    }
    return nullptr;
}

const SkeletonAsset* BoneSocketSystem::rigSkeleton(const FrameContext& ctx, EntityId entity, EntityId rig) {
    const Scene& scene = ctx.scene;

    const Animator* animator = scene.tryGet<Animator>(rig);
    if (!animator) {
        if (m_unrooted.report()) {
            LOG_WARNING(
                "Bone socket '%s' is not a direct child of a rig - a socket hangs "
                "off the entity carrying the Animator, not off a mesh under it",
                nameOf(scene, entity)
            );
        }
        return nullptr;
    }

    if (!animator->skeleton || !ctx.resources.isAlive(animator->skeleton)) {
        if (m_noSkeleton.report()) {
            LOG_WARNING(
                "Bone socket '%s' hangs off rig '%s', whose Animator names no "
                "skeleton - it stays where it last was",
                nameOf(scene, entity),
                nameOf(scene, rig)
            );
        }
        return nullptr;
    }

    const SkeletonAsset& skeleton = ctx.resources.get(animator->skeleton);
    if (skeleton.bones.empty()) {
        if (m_bonelessSkeleton.report()) {
            LOG_WARNING(
                "Bone socket '%s' hangs off rig '%s', whose skeleton '%s' has no "
                "bones - it stays where it last was",
                nameOf(scene, entity),
                nameOf(scene, rig),
                skeleton.name().c_str()
            );
        }
        return nullptr;
    }
    return &skeleton;
}

} // namespace Vkm::Engine

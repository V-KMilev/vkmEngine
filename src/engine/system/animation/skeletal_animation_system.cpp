#define VKM_LOG_CATEGORY "ANIM"

#include "system/animation/skeletal_animation_system.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <glm/gtc/epsilon.hpp>

#include "vkm_log/logger.h"

#include "core/clock.h"
#include "base/event/event_bus.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/render/mesh.h"
#include "ecs/hierarchy_operations.h"
#include "vkm_platform/threading/thread_pool.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/resource_manager.h"
#include "system/animation/animation_events.h"
#include "system/animation/pose/clip_pose.h"
#include "system/animation/playback.h"
#include "ecs/component/physics/ragdoll.h"
#include "system/animation/pose/ragdoll_pose.h"

namespace Vkm::Engine {

namespace {

constexpr float IDENTITY_SHARE = 1e-4f;  ///< How far a skinned mesh's own Transform may be from identity before it is logged, as a share; its position's against the mesh's size.

bool isIdentity(const Transform& transform, const Math::AABB& bounds) {
    const float reach = IDENTITY_SHARE * glm::length(bounds.max - bounds.min);
    return glm::length(transform.position) <= reach
        && glm::all(glm::epsilonEqual(transform.scale, glm::vec3(1.0f), IDENTITY_SHARE))
        && std::abs(std::abs(transform.rotation.w) - 1.0f) <= IDENTITY_SHARE;
}

const Ragdoll* drivingRagdoll(const Scene& scene, EntityId rig) {
    const EntityId owner = HierarchyOperations::findInSelfOrAncestors<Ragdoll>(scene, rig);
    if (!owner) return nullptr;
    const Ragdoll& ragdoll = scene.get<Ragdoll>(owner);
    if (!ragdoll.active || ragdoll.bones.empty()) return nullptr;
    return ragdollRig(scene, owner) == rig ? &ragdoll : nullptr;
}

} // namespace

void SkeletalAnimationSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("SkeletalAnimationSystem");

    ctx.poses = &m_poses;

    // While time stands still, no tick shows what the editor or a behavior changed, so every rig is posed again. So it is in a new world, which uses the same entity slots.
    if (!ctx.clock.isStopped() && ctx.scene.epoch() == m_epoch && reposeRagdolls(ctx)) {
        poseBetweenTicks(ctx, ctx.window ? ctx.clock.secondsPastTick() : 0.0f);
        return;
    }
    const bool announceMarkers = false;
    run(ctx, 0.0f, announceMarkers);
}

bool SkeletalAnimationSystem::reposeRagdolls(FrameContext& ctx) {
    const Scene& scene = ctx.scene;
    bool any = false;
    for (RigWork& work : m_work) {
        const EntityId rig = scene.liveAt(work.entityIndex);
        const Animator* animator = scene.tryGet<Animator>(rig);
        if (!animator || !ctx.resources.isAlive(animator->skeleton)) return false;
        const SkeletonAsset& skeleton = ctx.resources.get(animator->skeleton);
        const Ragdoll* ragdoll = drivingRagdoll(scene, rig);
        if (&skeleton != work.skeleton || (ragdoll != nullptr) != (work.ragdoll != nullptr)) return false;
        work.ragdoll = ragdoll;
        any          = any || ragdoll;
    }
    if (!any) return true;

    m_ragdollBodies.clear();
    for (RigWork& work : m_work) {
        if (!work.ragdoll) continue;
        const EntityId rig = scene.liveAt(work.entityIndex);
        work.firstBody = static_cast<uint32_t>(m_ragdollBodies.size());
        gatherRagdollBodies(scene, *work.ragdoll, m_ragdollBodies);
        work.toRig = HierarchyOperations::bodySpaceOf(scene, rig).fromWorld;
    }
    for (const RigWork& work : m_work) {
        if (!work.ragdoll) continue;
        composeRagdollPose(
            *work.ragdoll,
            m_ragdollBodies.data() + work.firstBody,
            *work.skeleton,
            work.toRig,
            m_poses.writeTo(work.slice)
        );
    }
    return true;
}

void SkeletalAnimationSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("SkeletalAnimationSystem::fixed");
    const bool announceMarkers = true;
    run(ctx, ctx.clock.fixedStep(), announceMarkers);
}

void SkeletalAnimationSystem::run(FrameContext& ctx, float step, bool announceMarkers) {
    m_poses.clear();
    m_work.clear();
    m_overlays.clear();
    m_ragdollBodies.clear();
    m_epoch   = ctx.scene.epoch();
    ctx.poses = &m_poses;

    poseRigs(ctx, step);
    if (announceMarkers) publishMarkers(ctx);

    m_clipMismatch.endPass();
    m_rigMismatch.endPass();
    m_meshOffset.endPass();
}

void SkeletalAnimationSystem::poseRigs(FrameContext& ctx, float step) {
    Scene& scene = ctx.scene;
    gatherRigs(ctx, step);
    if (m_work.empty()) return;

    for (const RigWork& work : m_work) {
        const EntityId rig = scene.liveAt(work.entityIndex);
        m_poses.mapEntity(rig, work.slice);
        // The rig's own entity can have a skinned mesh.
        checkSkinnedMesh(scene, ctx.resources, rig, *work.skeleton, true);
        stampDescendants(scene, ctx.resources, rig, work);
    }
    evaluateRigs(ctx, step);
}

void SkeletalAnimationSystem::gatherOverlays(
    const ResourceManager& resources,
    const Animator& animator,
    RigWork& work,
    float seconds
) {
    work.firstOverlay = static_cast<uint32_t>(m_overlays.size());
    for (const PoseOverlay& one : animator.overlays) {
        const AnimationClipAsset* clip = resolveClip(resources, one.clip, *work.skeleton);
        if (clip) m_overlays.push_back({clip, overlayWeight(one, seconds)});
    }
    work.overlayCount = static_cast<uint32_t>(m_overlays.size()) - work.firstOverlay;
}

PoseSample SkeletalAnimationSystem::sampleOf(
    const RigWork& work,
    const Animator& animator,
    float seconds
) const {
    PoseSample sample = samplePose(animator, work.clip, work.fadeClip, seconds);
    sample.overlays     = m_overlays.data() + work.firstOverlay;
    sample.overlayCount = work.overlayCount;
    return sample;
}

void SkeletalAnimationSystem::gatherRigs(FrameContext& ctx, float step) {
    Scene& scene    = ctx.scene;
    auto* animators = scene.storage<Animator>();
    if (!animators) return;

    const ResourceManager& resources = ctx.resources;
    const auto animatorCount = static_cast<uint32_t>(animators->size());

    for (uint32_t i = 0; i < animatorCount; ++i) {
        Animator& animator = animators->dataAt(i);
        if (!animator.skeleton || !resources.isAlive(animator.skeleton)) continue;

        const SkeletonAsset& skeleton = resources.get(animator.skeleton);
        if (skeleton.bones.empty()) continue;
        if (step > 0.0f) startNextClip(animator);

        RigWork work;
        work.animatorIndex = i;
        work.entityIndex   = animators->keyAt(i);
        work.skeleton      = &skeleton;

        work.clip     = resolveClip(resources, animator.clip,     skeleton);
        work.fadeClip = resolveClip(resources, animator.fadeFrom, skeleton);
        work.slice    = m_poses.addSlice(static_cast<uint32_t>(skeleton.bones.size()));

        // Read here, because the parallel part must not use the scene.
        const EntityId rigEntity = scene.liveAt(work.entityIndex);
        if (const Ragdoll* ragdoll = drivingRagdoll(scene, rigEntity)) {
            work.ragdoll   = ragdoll;
            work.firstBody = static_cast<uint32_t>(m_ragdollBodies.size());
            gatherRagdollBodies(scene, *ragdoll, m_ragdollBodies);
            // WorldTransform still has the last frame's matrix.
            work.toRig = HierarchyOperations::bodySpaceOf(scene, rigEntity).fromWorld;
        } else {
            advanceOverlays(animator, step);
            gatherOverlays(resources, animator, work, 0.0f);
        }

        m_work.push_back(std::move(work));
    }

    // The order of the markers affects the simulation, and the storage's order depends on its history.
    std::sort(
        m_work.begin(),
        m_work.end(),
        [](const RigWork& a, const RigWork& b) { return a.entityIndex < b.entityIndex; }
    );
}

void SkeletalAnimationSystem::evaluateRigs(FrameContext& ctx, float step) {
    auto* animators = ctx.scene.storage<Animator>();

    // Each iteration writes one Animator and one slice, which no other uses.
    PROFILE_SCOPE("SkeletalAnimation/Evaluate");
    Platform::parallelFor(m_work.size(), [&](size_t i) {
        RigWork& work = m_work[i];
        Animator& animator = animators->dataAt(work.animatorIndex);

        // A ragdoll's clip stands still.
        if (work.ragdoll) {
            composeRagdollPose(
                *work.ragdoll,
                m_ragdollBodies.data() + work.firstBody,
                *work.skeleton,
                work.toRig,
                m_poses.writeTo(work.slice)
            );
            return;
        }
        work.step = advancePlayback(
            animator,
            work.clip     ? work.clip->duration     : 0.0f,
            work.fadeClip ? work.fadeClip->duration : 0.0f,
            step
        );
        // A fade that comes in the middle of this one starts from what this tick shows.
        BonePose* shown = nullptr;
        if (animator.fadeRemaining > 0.0f) {
            animator.shownPose.resize(work.skeleton->bones.size());
            shown = animator.shownPose.data();
        }
        composePose(*work.skeleton, sampleOf(work, animator, 0.0f), m_poses.writeTo(work.slice), shown);
    });
}

void SkeletalAnimationSystem::poseBetweenTicks(FrameContext& ctx, float seconds) {
    if (seconds <= 0.0f) return;

    // A behavior may have changed the clips after the tick.
    Scene& scene = ctx.scene;
    m_betweenTicks.clear();
    m_overlays.clear();
    for (RigWork& work : m_work) {
        if (work.ragdoll) continue;
        const Animator& animator = scene.get<Animator>(scene.liveAt(work.entityIndex));
        const bool added = !animator.overlays.empty() || !animator.adjust.empty();
        if (!animator.playing && animator.fadeRemaining <= 0.0f && !added) continue;
        work.clip     = resolveClip(ctx.resources, animator.clip, *work.skeleton);
        work.fadeClip = resolveClip(ctx.resources, animator.fadeFrom, *work.skeleton);
        gatherOverlays(ctx.resources, animator, work, seconds);
        m_betweenTicks.push_back(&work);
    }
    if (m_betweenTicks.empty()) return;

    PROFILE_SCOPE("SkeletalAnimation/BetweenTicks");
    Platform::parallelFor(m_betweenTicks.size(), [&](size_t i) {
        const RigWork& work = *m_betweenTicks[i];
        const Animator& animator = scene.get<Animator>(scene.liveAt(work.entityIndex));
        composePose(*work.skeleton, sampleOf(work, animator, seconds), m_poses.writeTo(work.slice));
    });
}

void SkeletalAnimationSystem::publishMarkers(FrameContext& ctx) {
    for (const RigWork& work : m_work) {
        if (!work.clip || work.clip->markers.empty()) continue;

        const EntityId rig = ctx.scene.liveAt(work.entityIndex);
        for (const ClipMarker& marker : work.clip->markers) {
            if (!crossesMarker(work.step, marker.time, work.clip->duration)) continue;
            // Queued, because a listener may change the storages that this loop reads.
            ctx.events.enqueue(AnimationEvent{rig, marker.name});
        }
    }
}

const AnimationClipAsset* SkeletalAnimationSystem::resolveClip(
    const ResourceManager& resources,
    const AnimationClipHandle& handle,
    const SkeletonAsset& skeleton
) {
    if (!handle || !resources.isAlive(handle)) return nullptr;

    const AnimationClipAsset& clip = resources.get(handle);
    if (!clipFitsRig(clip, skeleton)) {
        if (m_clipMismatch.report()) {
            LOG_WARNING(
                "Clip '%s' (rig '%s', %zu bones) does not fit rig '%s' (%zu bones) - "
                "holding the bind pose",
                clip.name().c_str(),
                clip.skeleton.c_str(),
                clip.bones.size(),
                skeleton.name().c_str(),
                skeleton.bones.size()
            );
        }
        return nullptr;
    }
    return &clip;
}

void SkeletalAnimationSystem::stampDescendants(
    Scene& scene,
    const ResourceManager& resources,
    EntityId entity,
    const RigWork& work
) {
    m_stamping.assign(1, entity);
    for (size_t i = 0; i < m_stamping.size(); ++i) {
        HierarchyOperations::forEachChild(scene, m_stamping[i], [&](EntityId child) {
            // A rig below this one has its own slice.
            if (scene.has<Animator>(child)) return;
            m_poses.mapEntity(child, work.slice);
            checkSkinnedMesh(scene, resources, child, *work.skeleton, false);
            m_stamping.push_back(child);
        });
    }
}

void SkeletalAnimationSystem::checkSkinnedMesh(
    const Scene& scene,
    const ResourceManager& resources,
    EntityId entity,
    const SkeletonAsset& skeleton,
    bool onRig
) {
    const Mesh* mesh = scene.tryGet<Mesh>(entity);
    if (!mesh || !mesh->mesh || !resources.isAlive(mesh->mesh)) return;

    const MeshAsset& asset = resources.get(mesh->mesh);
    if (asset.skin.empty()) return;

    if (asset.skeleton != skeleton.name() && m_rigMismatch.report()) {
        LOG_WARNING(
            "Mesh '%s' is skinned to rig '%s' but sits under '%s' - "
            "its bone indices address the wrong joints",
            asset.name().c_str(),
            asset.skeleton.c_str(),
            skeleton.name().c_str()
        );
    }

    // The bones' matrices already put the vertices in the rig's space.
    const Transform* local = onRig ? nullptr : scene.tryGet<Transform>(entity);
    if (local && !isIdentity(*local, asset.bounds) && m_meshOffset.report()) {
        LOG_WARNING(
            "Skinned mesh '%s' does not sit at its rig's origin - "
            "skinned vertices are already in rig space, so its own "
            "transform is applied twice",
            asset.name().c_str()
        );
    }
}

} // namespace Vkm::Engine

#include "system/physics/ragdoll_system.h"

#include <cmath>
#include <string>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "core/clock.h"
#include "base/math/rotation.h"
#include "debug/error/engine_error_log.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/hierarchy_operations.h"
#include "core/frame/pose_buffer.h"

namespace Vkm::Engine {

namespace {

constexpr float STALE_SCALE_TOLERANCE = 0.01f;  ///< How far the rig's scale may be from the one it was built with, as a share.

} // namespace

void RagdollSystem::init(FrameContext& ctx) {
    m_scene = &ctx.scene;
    ctx.scene.addObserver(this);
}

void RagdollSystem::shutdown(FrameContext& ctx) {
    ctx.scene.removeObserver(this);
    m_scene = nullptr;
}

void RagdollSystem::onEntityDestroyed(EntityId id) {
    if (!m_scene) return;

    // Called before the entity's components are removed. Destroying the bones calls this again for each, but they have no Ragdoll.
    const Ragdoll* ragdoll = m_scene->tryGet<Ragdoll>(id);
    if (!ragdoll) return;

    destroyRagdollBodies(*m_scene, *ragdoll);
}

void RagdollSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("RagdollSystem");

    Scene& scene = ctx.scene;
    if (auto* storage = scene.storage<Ragdoll>()) {
        const uint32_t count = static_cast<uint32_t>(storage->size());
        for (uint32_t i = 0; i < count; ++i) {
            Ragdoll& ragdoll = storage->dataAt(i);
            if (ragdoll.bones.empty()) continue;
            pinRoot(scene, ragdoll);
            if (ragdoll.active) {
                wakeHandedOver(scene, ragdoll);
            } else {
                poseBones(ctx, scene.liveAt(storage->keyAt(i)), ragdoll);
            }
        }
    }
    m_scaled.endPass();
}

void RagdollSystem::pinRoot(Scene& scene, Ragdoll& ragdoll) {
    Transform* rootAt = ragdoll.root ? scene.tryGet<Transform>(ragdoll.root) : nullptr;
    if (ragdoll.active && rootAt) {
        // Otherwise whatever moves the character would drag the fallen body along.
        if (!ragdoll.pinned) {
            ragdoll.pinnedWorld = HierarchyOperations::computeWorldMatrix(scene, ragdoll.root);
            ragdoll.rootRest    = *rootAt;
            ragdoll.pinned      = true;
        } else {
            const EntityId parent = HierarchyOperations::parentOf(scene, ragdoll.root);
            *rootAt = HierarchyOperations::localTransformUnder(scene, parent, ragdoll.pinnedWorld);
        }
    } else if (ragdoll.pinned) {
        if (rootAt) *rootAt = ragdoll.rootRest;
        ragdoll.pinned = false;
    }
}

void RagdollSystem::wakeHandedOver(Scene& scene, Ragdoll& ragdoll) {
    for (RagdollBone& bone : ragdoll.bones) {
        bone.posed = false;
        // Only once: woken in every tick, a ragdoll that lies still could never sleep.
        if (!ragdoll.held) continue;
        if (Rigidbody* body = scene.tryGet<Rigidbody>(bone.body)) Rigidbody::wake(*body);
    }
    ragdoll.held = false;
}

void RagdollSystem::poseBones(FrameContext& ctx, EntityId self, Ragdoll& ragdoll) {
    Scene& scene = ctx.scene;
    const EntityId rigNode = HierarchyOperations::findInSelfOrDescendants<Animator>(scene, self);

    const PoseSlice* slice = nullptr;
    if (ctx.poses && rigNode) slice = ctx.poses->sliceOf(rigNode);

    const glm::mat4 rigWorld = rigNode
        ? HierarchyOperations::computeWorldMatrix(scene, rigNode)
        : glm::mat4(1.0f);

    // The bones are children of the group entity.
    const EntityId under     = ragdoll.root ? ragdoll.root : self;
    const glm::mat4 toParent = glm::inverse(HierarchyOperations::computeWorldMatrix(scene, under));
    warnIfRescaled(scene, self, ragdoll, rigWorld);

    ragdoll.held = true;
    for (RagdollBone& bone : ragdoll.bones) {
        const bool wasPosed = bone.posed;
        bone.posed = false;

        Rigidbody* body = scene.tryGet<Rigidbody>(bone.body);
        if (!body || !slice || bone.bone < 0) continue;
        const uint32_t index = static_cast<uint32_t>(bone.bone);
        if (index >= slice->count) continue;

        Transform* transform = scene.tryGet<Transform>(bone.body);
        if (!transform) continue;

        // The body is centered on the limb, but the bone is at the limb's start.
        const glm::mat4 boneWorld = rigWorld * ctx.poses->global()[slice->first + index];
        const glm::mat4 bodyWorld = boneWorld * glm::inverse(bone.bodyFromBone);

        const glm::mat4 bodyLocal = toParent * bodyWorld;

        transform->position = glm::vec3(bodyLocal[3]);
        transform->rotation = Math::worldRotationOf(bodyLocal);
        // The physics left the body somewhere else, and the jump must not count as a speed.
        if (!wasPosed) Rigidbody::markTeleport(*body);
        bone.posed = true;
    }
}

void RagdollSystem::warnIfRescaled(
    const Scene& scene,
    EntityId self,
    const Ragdoll& ragdoll,
    const glm::mat4& rigWorld
) {
    // The rig's own scale is compared and not a bone's, because a clip may scale a bone on purpose.
    const float scaleNow = glm::length(glm::vec3(rigWorld[0])) / ragdoll.rigScale;
    if (std::abs(scaleNow - 1.0f) > STALE_SCALE_TOLERANCE && m_scaled.report()) {
        const Name* name = scene.tryGet<Name>(self);
        const std::string message = "its bones were built for its rig at another scale (now x"
            + std::to_string(scaleNow) + "); rebuild the ragdoll";
        reportError("Physics", name ? name->value : "a ragdoll", message);
    }
}

} // namespace Vkm::Engine

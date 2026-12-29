#include "system/animation/animation_system.h"

#include <algorithm>

#include <glm/glm.hpp>

#include "vkm_physics/geometry/rotation.h"
#include "vkm_physics/tolerance.h"

#include "core/clock.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/net/net_jumps.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/hierarchy_operations.h"
#include "net/net_session.h"
#include "vkm_platform/threading/thread_pool.h"
#include "system/animation/playback.h"
#include "system/physics/drawn_ahead.h"

namespace Vkm::Engine {

namespace {

bool endsWhereItBegan(const Animation& animation, float duration) {
    Transform first, last;
    AnimationSystem::poseAt(animation, 0.0f, first);
    AnimationSystem::poseAt(animation, duration, last);
    // A turn is measured by the arc that it makes at one meter.
    const float apart = std::max({
        glm::distance(first.position, last.position),
        glm::length(Physics::rotationBetween(first.rotation, last.rotation)),
        glm::distance(first.scale, last.scale)
    });
    return apart <= Physics::CONTACT_TOLERANCE;
}

// Without the mark, the jump would give each body it carries a very high speed.
void markJump(Scene& scene, EntityId id) {
    for (const EntityId part : HierarchyOperations::collectSubtree(scene, id)) {
        if (Rigidbody* body = scene.tryGet<Rigidbody>(part)) Rigidbody::markTeleport(*body);
    }
    if (!scene.has<Rigidbody>(id)) ++scene.getOrAdd<NetJumps>(id).count;
}

} // namespace

void AnimationSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("AnimationSystem");

    auto& scene = ctx.scene;
    const float simDelta = ctx.clock.fixedStep();

    auto* animStorage = scene.storage<Animation>();
    if (!animStorage) return;
    // It may be null.
    auto* transforms = scene.storage<Transform>();

    m_jumped.assign(animStorage->size(), 0);
    // Each iteration writes only its own entity's components, and its own m_jumped.
    Platform::parallelFor(animStorage->size(), [&](size_t i) {
        const uint32_t entityIdx = animStorage->keyAt(static_cast<uint32_t>(i));
        // On a client, the server's own clip moves what the server sends.
        if (!ctx.net.simulates(scene, scene.liveAt(entityIdx))) return;

        Animation& animation = animStorage->dataAt(static_cast<uint32_t>(i));

        // Started here and not on load, so that a scene that is only open stays still.
        const bool starting = animation.playOnStart && !animation.started;
        if (starting) {
            animation.started = true;
            animation.playing = true;
        }
        if (!animation.playing) return;

        const float duration = Animation::computeDuration(animation);
        const float delta    = simDelta * animation.speed;
        const bool rewound   = rewindSpentHead(animation.time, duration, delta, animation.looping);
        const HeadMove move  = advanceHead(animation.time, duration, delta, animation.looping);
        if (move == HeadMove::RanOut) animation.playing = false;

        if (transforms && transforms->contains(entityIdx)) {
            poseAt(animation, animation.time, transforms->get(entityIdx));
        }
        const bool startsAgain = rewound || move == HeadMove::Wrapped;
        m_jumped[i] = starting || (startsAgain && !endsWhereItBegan(animation, duration));
    });

    for (uint32_t i = 0; i < m_jumped.size(); ++i) {
        if (m_jumped[i]) markJump(scene, scene.liveAt(animStorage->keyAt(i)));
    }
}

void AnimationSystem::poseAt(const Animation& animation, float time, Transform& transform) {
    if (!animation.position.keyframes.empty()) transform.position = animation.position.valueAt(time);
    if (!animation.rotation.keyframes.empty()) transform.rotation = animation.rotation.valueAt(time);
    if (!animation.scale.keyframes.empty())    transform.scale    = animation.scale.valueAt(time);
}

void AnimationSystem::gatherDrawnPoses(
    const Scene& scene,
    const NetSession& net,
    float ahead,
    std::vector<DrawnPose>& poses
) {
    poses.clear();
    if (ahead <= 0.0f) return;

    PROFILE_SCOPE("AnimationsAhead");
    scene.forEach<Animation, Transform>([&](EntityId id, const Animation& animation, const Transform& at) {
        if (animation.playing && net.simulates(scene, id)) poses.push_back({id, at});
    });
    Platform::parallelFor(poses.size(), [&](size_t i) {
        Transform& at = poses[i].local;
        const Animation& animation = scene.get<Animation>(poses[i].entity);

        // What something else has moved since the tick stays there.
        Transform left = at;
        poseAt(animation, animation.time, left);
        if (left.position != at.position || left.rotation != at.rotation || left.scale != at.scale) return;

        const float duration = Animation::computeDuration(animation);
        const float delta    = ahead * animation.speed;
        float time = animation.time;
        const HeadMove move = advanceHead(time, duration, delta, animation.looping);
        if (move == HeadMove::Wrapped && !endsWhereItBegan(animation, duration)) time = delta > 0.0f ? duration : 0.0f;
        poseAt(animation, time, at);
    });
}

} // namespace Vkm::Engine

#include "system/animation/animation_system.h"

#include "core/clock.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/rigidbody.h"
#include "vkm_platform/threading/thread_pool.h"
#include "system/animation/playback.h"

namespace Vkm::Engine {

void AnimationSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("AnimationSystem");

    auto& scene = ctx.scene;
    const float simDelta = ctx.clock.fixedStep();

    auto* animStorage = scene.storage<Animation>();
    if (!animStorage) return;
    // Either may be null.
    auto* transforms = scene.storage<Transform>();
    auto* bodies     = scene.storage<Rigidbody>();

    // Each iteration writes only its own entity's components.
    Platform::parallelFor(animStorage->size(), [&](size_t i) {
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

        const uint32_t entityIdx = animStorage->keyAt(static_cast<uint32_t>(i));
        if (transforms && transforms->contains(entityIdx)) {
            poseAt(animation, animation.time, transforms->get(entityIdx));
        }
        // Without the mark, the jump would give the body a very high speed.
        const bool jumped = starting || rewound || move == HeadMove::Wrapped;
        if (jumped && bodies && bodies->contains(entityIdx)) Rigidbody::markTeleport(bodies->get(entityIdx));
    });
}

void AnimationSystem::poseAt(const Animation& animation, float time, Transform& transform) {
    if (!animation.position.keyframes.empty()) transform.position = animation.position.valueAt(time);
    if (!animation.rotation.keyframes.empty()) transform.rotation = animation.rotation.valueAt(time);
    if (!animation.scale.keyframes.empty())    transform.scale    = animation.scale.valueAt(time);
}

} // namespace Vkm::Engine

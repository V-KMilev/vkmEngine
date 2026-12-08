#pragma once

#include "ecs/component/animation/animator.h"
#include "core/frame/pose_buffer.h"

namespace Vkm::Engine {

struct AnimationClipAsset;
struct SkeletonAsset;

/**
 * @brief The clips that a rig shows at one moment, how much of each, and what a behavior adds to them.
 */
struct PoseSample {
    const AnimationClipAsset* clip = nullptr;  ///< Null for the bind pose.
    float                     time = 0.0f;     ///< In seconds.

    const AnimationClipAsset* from     = nullptr;  ///< The clip being faded out; null when none is.
    float                     fromTime = 0.0f;     ///< In seconds.

    float weight = 1.0f;  ///< The share of `clip`: 0 shows only `from`.

    const BoneAdjust* adjust      = nullptr;  ///< Applied after the mix. Points into the Animator, which must not change meanwhile.
    uint32_t          adjustCount = 0;
};

/**
 * @brief What @p animator shows @p seconds after its last tick.
 *
 * @param animator As its last tick left it.
 * @param clip     The clip that plays; null for the bind pose.
 * @param from     The clip being faded out; null when none is.
 * @param seconds  Seconds of simulation, 0 for the tick itself.
 * @return Points to @p animator's adjustments.
 */
PoseSample samplePose(
    const Animator& animator,
    const AnimationClipAsset* clip,
    const AnimationClipAsset* from,
    float seconds
);

/**
 * @brief Write a rig's pose, its skinning matrices and its bounds.
 *
 * @param skeleton Must pass findSkeletonFault(), which is not checked here.
 * @param sample   Its clips must fit this rig and pass findClipFault(), which is not checked here.
 * @param out      Has room for every bone of the skeleton.
 */
void composePose(const SkeletonAsset& skeleton, const PoseSample& sample, const PoseWrite& out);

} // namespace Vkm::Engine

#pragma once

#include "ecs/component/animation/animator.h"
#include "core/frame/pose_buffer.h"

namespace Vkm::Engine {

struct AnimationClipAsset;
struct SkeletonAsset;

/// A clip whose first frame the bones it turns take (Animator::overlay), at one moment.
struct OverlayClip {
    const AnimationClipAsset* clip   = nullptr;  ///< Never null in a PoseSample.
    float                     weight = 0.0f;     ///< From 0 to 1.
};

/**
 * @brief The clips that a rig shows at one moment, how much of each, and what a behavior adds to them.
 */
struct PoseSample {
    const AnimationClipAsset* clip = nullptr;  ///< Null for the bind pose.
    float                     time = 0.0f;     ///< In seconds.

    const AnimationClipAsset* from     = nullptr;  ///< The clip being faded out; null when none is.
    float                     fromTime = 0.0f;     ///< In seconds.

    const BonePose* fromPose      = nullptr;  ///< The pose being faded out when no clip is, each bone's relative to its parent. Points into the Animator.
    uint32_t        fromPoseCount = 0;        ///< One for each bone of the rig, or it is not shown.

    float weight = 1.0f;  ///< The share of `clip`: 0 shows only `from`.

    const OverlayClip* overlays     = nullptr;  ///< Laid over the mix. While one takes over from another, a bone that both turn goes straight across.
    uint32_t           overlayCount = 0;

    const BoneAdjust* adjust      = nullptr;  ///< Applied after the overlays. Points into the Animator, which must not change meanwhile.
    uint32_t          adjustCount = 0;
};

/**
 * @brief What @p animator shows @p seconds after its last tick.
 *
 * @param animator As its last tick left it.
 * @param clip     The clip that plays; null for the bind pose.
 * @param from     The clip being faded out; null when none is.
 * @param seconds  Seconds of simulation, 0 for the tick itself.
 * @return Points to @p animator's adjustments. Its overlays are the caller's to add.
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
 * @param mixed    Null, or room for every bone, which gets its pose after the mix and before the overlays and the adjustments, relative to its parent.
 */
void composePose(const SkeletonAsset& skeleton, const PoseSample& sample, const PoseWrite& out, BonePose* mixed = nullptr);

} // namespace Vkm::Engine

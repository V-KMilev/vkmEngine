#include "system/animation/pose/clip_pose.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "base/math/rotation.h"
#include "ecs/component/scene/transform.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "system/animation/playback.h"

namespace Vkm::Engine {

namespace {

struct KeyPair {
    uint32_t a = 0;
    uint32_t b = 0;
    float    t = 0.0f;
};

KeyPair locateKeys(const std::vector<float>& times, const ClipChannel& channel, float time) {
    const auto begin = times.begin() + channel.first;
    const auto end   = begin + channel.count;

    const auto it = std::upper_bound(begin, end, time);
    if (it == begin) return {channel.first, channel.first, 0.0f};
    if (it == end) {
        const uint32_t last = channel.first + channel.count - 1;
        return {last, last, 0.0f};
    }

    const auto b     = static_cast<uint32_t>(it - times.begin());
    const uint32_t a = b - 1;
    const float span = times[b] - times[a];
    return {a, b, span > 0.0f ? (time - times[a]) / span : 0.0f};
}

void sampleBone(const AnimationClipAsset& clip, uint32_t bone, float time, Transform& local) {
    const ClipBone& channels = clip.bones[bone];

    if (channels.position.count > 0) {
        const KeyPair k = locateKeys(clip.positionTimes, channels.position, time);
        local.position = glm::mix(clip.positions[k.a], clip.positions[k.b], k.t);
    }
    if (channels.rotation.count > 0) {
        const KeyPair k = locateKeys(clip.rotationTimes, channels.rotation, time);
        local.rotation = glm::slerp(clip.rotations[k.a], clip.rotations[k.b], k.t);
    }
    if (channels.scale.count > 0) {
        const KeyPair k = locateKeys(clip.scaleTimes, channels.scale, time);
        local.scale = glm::mix(clip.scales[k.a], clip.scales[k.b], k.t);
    }
}

// The offset is in meters of the rig's space. Under a parent whose scale differs by axis, the rotation is about a slightly skewed axis.
void adjustFully(Transform& local, const BoneAdjust& adjust, const glm::mat4* parentGlobal) {
    local.scale *= adjust.scale;
    if (!parentGlobal) {
        local.rotation = adjust.absolute ? adjust.rotation : adjust.rotation * local.rotation;
        local.position += adjust.offset;
        return;
    }

    const glm::quat parentRotation = Math::worldRotationOf(*parentGlobal);
    local.rotation = adjust.absolute
        ? glm::inverse(parentRotation) * adjust.rotation
        : glm::inverse(parentRotation) * adjust.rotation * parentRotation * local.rotation;
    // A parent scaled to zero has no inverse.
    const glm::mat3 parentAxes(*parentGlobal);
    if (glm::determinant(parentAxes) != 0.0f) local.position += glm::inverse(parentAxes) * adjust.offset;
}

// Between the clip's pose and the fully adjusted one, so a weight of 1 is exactly the full change and 0 none.
void adjustBone(Transform& local, const BoneAdjust& adjust, const glm::mat4* parentGlobal) {
    if (!(adjust.weight > 0.0f)) return;
    const Transform clip = local;
    adjustFully(local, adjust, parentGlobal);
    if (adjust.weight >= 1.0f) return;
    local.rotation = glm::slerp(clip.rotation, local.rotation, adjust.weight);
    local.position = glm::mix(clip.position, local.position, adjust.weight);
    local.scale    = glm::mix(clip.scale, local.scale, adjust.weight);
}

const glm::quat& overlayTurn(const SkeletonAsset& skeleton, const AnimationClipAsset& clip, uint32_t bone) {
    const ClipChannel& turn = clip.bones[bone].rotation;
    return turn.count > 0 ? clip.rotations[turn.first] : skeleton.bindPose[bone].rotation;
}

// The rotation that an overlay gives a bone, relative to its parent as posed now.
glm::quat overlayRotation(
    const SkeletonAsset& skeleton,
    const AnimationClipAsset& clip,
    uint32_t bone,
    const glm::mat4* parentGlobal
) {
    glm::quat turn = overlayTurn(skeleton, clip, bone);
    const int32_t parent = skeleton.bones[bone].parent;
    if (parent < 0 || clip.bones[static_cast<uint32_t>(parent)].rotation.count > 0) return turn;
    // The topmost: where the clip has it on a body in its bind pose, whatever the body does under it.
    for (int32_t up = parent; up >= 0; up = skeleton.bones[static_cast<uint32_t>(up)].parent) {
        turn = overlayTurn(skeleton, clip, static_cast<uint32_t>(up)) * turn;
    }
    return glm::inverse(Math::worldRotationOf(*parentGlobal)) * turn;
}

void overlayBone(
    Transform& local,
    const SkeletonAsset& skeleton,
    const PoseSample& sample,
    uint32_t bone,
    const glm::mat4* parentGlobal
) {
    // The overlays are mixed among themselves first, or the clip playing would show through while one takes over from another.
    glm::quat over  = local.rotation;
    float     total = 0.0f;
    for (uint32_t i = 0; i < sample.overlayCount; ++i) {
        const OverlayClip& one = sample.overlays[i];
        if (!(one.weight > 0.0f) || one.clip->bones[bone].rotation.count == 0) continue;
        total += one.weight;
        over = glm::slerp(over, overlayRotation(skeleton, *one.clip, bone, parentGlobal), one.weight / total);
    }
    if (total > 0.0f) local.rotation = total < 1.0f ? glm::slerp(local.rotation, over, total) : over;
}

} // namespace

PoseSample samplePose(
    const Animator& animator,
    const AnimationClipAsset* clip,
    const AnimationClipAsset* from,
    float seconds
) {
    PlaybackHeads heads = PlaybackHeads::of(animator);
    if (seconds > 0.0f) {
        advanceHeads(animator, heads, clip ? clip->duration : 0.0f, from ? from->duration : 0.0f, seconds);
    }

    PoseSample sample;
    sample.clip          = clip;
    sample.time          = heads.time;
    sample.from          = from;
    sample.fromTime      = heads.fadeTime;
    sample.fromPose      = animator.fadePose.data();
    sample.fromPoseCount = static_cast<uint32_t>(animator.fadePose.size());
    sample.adjust        = animator.adjust.data();
    sample.adjustCount   = static_cast<uint32_t>(animator.adjust.size());
    sample.weight = (animator.fadeDuration > 0.0f && heads.fadeRemaining > 0.0f)
        ? 1.0f - heads.fadeRemaining / animator.fadeDuration
        : 1.0f;
    return sample;
}

void composePose(const SkeletonAsset& skeleton, const PoseSample& sample, const PoseWrite& out, BonePose* mixed) {
    const auto count = static_cast<uint32_t>(skeleton.bones.size());

    const float weight   = std::clamp(sample.weight, 0.0f, 1.0f);
    const bool  posed    = !sample.from && sample.fromPose && sample.fromPoseCount == count;
    const bool  blending = (sample.from || posed) && weight < 1.0f;

    for (uint32_t i = 0; i < count; ++i) {
        Transform local = Transform::fromPose(skeleton.bindPose[i]);
        if (sample.clip) sampleBone(*sample.clip, i, sample.time, local);

        if (blending) {
            Transform leaving = Transform::fromPose(posed ? sample.fromPose[i] : skeleton.bindPose[i]);
            if (!posed) sampleBone(*sample.from, i, sample.fromTime, leaving);
            local.position = glm::mix(leaving.position, local.position, weight);
            local.rotation = glm::slerp(leaving.rotation, local.rotation, weight);
            local.scale    = glm::mix(leaving.scale, local.scale, weight);
        }
        if (mixed) mixed[i] = local.pose();

        const int32_t parent = skeleton.bones[i].parent;
        const glm::mat4* parentGlobal = parent < 0 ? nullptr : &out.global[parent];

        overlayBone(local, skeleton, sample, i, parentGlobal);
        for (uint32_t a = 0; a < sample.adjustCount; ++a) {
            if (sample.adjust[a].bone != static_cast<int32_t>(i)) continue;
            adjustBone(local, sample.adjust[a], parentGlobal);
        }

        const glm::mat4 bone = Transform::computeModelMatrix(local);
        out.global[i]  = (parent < 0) ? bone : out.global[parent] * bone;
        out.palette[i] = out.global[i] * skeleton.inverseBind[i];
    }

    finishSlice(out);
}

} // namespace Vkm::Engine

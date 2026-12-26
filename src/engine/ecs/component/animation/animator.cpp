#include "ecs/component/animation/animator.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

#include "vkm_log/assert.h"

#include "base/math/axes.h"
#include "base/math/rotation.h"

namespace Vkm::Engine {

namespace {

// What shows becomes what fades out.
void fadeFromShown(Animator& animator) {
    VKM_ASSERT(!animator.shownPose.empty(), "a fade that has moved was shown");
    std::swap(animator.fadePose, animator.shownPose);
    animator.shownPose.clear();
    animator.fadeFrom = {};
    animator.fadeTime = 0.0f;
}

} // namespace

BoneAdjust BoneAdjust::aimed(const SkeletonAsset& rig, int32_t bone, int32_t tip, const glm::vec3& toward) {
    const auto count = static_cast<int32_t>(rig.bones.size());
    const auto inRig = [&](int32_t index) { return index >= 0 && index < count; };
    if (!inRig(bone) || !inRig(tip) || !Math::hasDirection(toward)) return {};
    const glm::mat4 bind  = glm::inverse(rig.inverseBind[static_cast<size_t>(bone)]);
    const glm::mat4 end   = glm::inverse(rig.inverseBind[static_cast<size_t>(tip)]);
    const glm::vec3 along = glm::vec3(end[3] - bind[3]);
    if (!Math::hasDirection(along)) return {};
    BoneAdjust aim;
    aim.bone     = bone;
    aim.absolute = true;
    aim.rotation = glm::quat(glm::normalize(along), glm::normalize(toward)) * Math::worldRotationOf(bind);
    return aim;
}

void Animator::crossFadeTo(Animator& animator, AnimationClipHandle clip, float seconds, AnimationEnd end) {
    animator.next    = {};
    animator.ledFrom = {};
    const bool looping = end == AnimationEnd::Loop;
    const bool holds   = clip == animator.ended && !looping;
    if (clip == animator.clip && (animator.playing || holds)) return;

    // @p clip is the one fading out: the fade turns round where it stands, and the clip goes on from its own position.
    const bool fading = animator.fadeRemaining > 0.0f && animator.fadeDuration > 0.0f && seconds > 0.0f;
    if (fading && animator.fadeFrom && clip == animator.fadeFrom) {
        const float arrived = 1.0f - animator.fadeRemaining / animator.fadeDuration;
        animator.fadeFrom      = animator.clip;
        animator.clip          = clip;
        std::swap(animator.time, animator.fadeTime);
        animator.fadeLooping   = animator.looping;
        animator.looping       = looping;
        animator.fadeDuration  = seconds;
        animator.fadeRemaining = seconds * arrived;
        animator.fadePace      = animator.pace;
        animator.pace          = 1.0f;
        animator.playing       = !holds;
        // The fade had not moved yet, so there is nothing to fade from.
        if (animator.fadeRemaining <= 0.0f) endFade(animator);
        return;
    }

    if (fading) {
        // Until the fade has moved, what shows is still what it fades from.
        if (animator.fadeRemaining < animator.fadeDuration) fadeFromShown(animator);
        animator.fadeRemaining = seconds;
        animator.fadeDuration  = seconds;
    } else if (!animator.clip || seconds <= 0.0f) {
        // A cut.
        endFade(animator);
    } else {
        animator.fadeFrom      = animator.clip;
        animator.fadeTime      = animator.time;
        animator.fadeRemaining = seconds;
        animator.fadeDuration  = seconds;
        animator.fadeLooping   = animator.looping;
        animator.fadePace      = animator.pace;
        animator.fadePose.clear();
        animator.shownPose.clear();
    }

    animator.clip    = clip;
    animator.time    = 0.0f;
    animator.pace    = 1.0f;
    animator.looping = looping;
    animator.playing = true;
}

void Animator::crossFadeThen(Animator& animator, AnimationClipHandle clip, AnimationClipHandle next, float seconds) {
    if (animator.ledFrom && animator.ledFrom == clip && animator.clip == next) return;
    const bool goesOn = animator.clip == clip;
    // Another was asked for in between, so it plays from its start, also where it has just run out or still fades out.
    if (!goesOn) animator.ended = {};
    crossFadeTo(animator, clip, seconds, AnimationEnd::Hold);
    if (!goesOn) animator.time = 0.0f;
    animator.next     = next;
    animator.nextFade = seconds;
}

void Animator::endFade(Animator& animator) {
    animator.fadeFrom      = {};
    animator.fadeTime      = 0.0f;
    animator.fadeRemaining = 0.0f;
    animator.fadeDuration  = 0.0f;
    animator.fadePose.clear();
}

void Animator::overlay(Animator& animator, AnimationClipHandle clip, float seconds) {
    std::vector<PoseOverlay>& overlays = animator.overlays;
    if (seconds <= 0.0f) {
        overlays.clear();
        if (clip) overlays.push_back({clip, 1.0f});
        return;
    }
    const auto isAsked = [&](const PoseOverlay& one) { return one.clip == clip; };
    if (clip && std::none_of(overlays.begin(), overlays.end(), isAsked)) overlays.push_back({clip});
    for (PoseOverlay& one : overlays) one.rate = (isAsked(one) ? 1.0f : -1.0f) / seconds;
}

const SpeedClip* Animator::speedClipFor(const Animator& animator, float speed, Stance stance) {
    const std::vector<SpeedClip>& clips = animator.speedClips;
    const auto inStance = [&](const SpeedClip& entry) { return entry.stance == stance; };
    const auto isPlaying = [&](const SpeedClip& entry) {
        return entry.clip == animator.clip && inStance(entry);
    };
    const auto slowest = std::find_if(clips.begin(), clips.end(), inStance);
    if (slowest == clips.end()) return nullptr;
    const auto found   = std::find_if(slowest, clips.end(), isPlaying);
    const auto playing = found == clips.end() ? slowest : found;

    // A clip up to the one playing holds until the speed falls SPEED_BAND below its fromSpeed. One after it must be passed by as much.
    auto chosen = slowest;
    for (auto entry = std::next(slowest); entry != clips.end(); ++entry) {
        if (!inStance(*entry)) continue;
        const float edge = entry->fromSpeed * (entry <= playing ? 1.0f - SPEED_BAND : 1.0f + SPEED_BAND);
        if (speed >= edge) chosen = entry;
    }
    return &*chosen;
}

float Animator::paceFor(const SpeedClip& entry, float speed) {
    if (entry.naturalSpeed <= 0.0f) return 1.0f;
    return std::clamp(speed / entry.naturalSpeed, 0.0f, MAX_PLAY_SPEED);
}

} // namespace Vkm::Engine

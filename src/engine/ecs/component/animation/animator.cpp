#include "ecs/component/animation/animator.h"

#include <algorithm>
#include <utility>

namespace Vkm::Engine {

void Animator::crossFadeTo(Animator& animator, AnimationClipHandle clip, float seconds, AnimationEnd end) {
    if (clip == animator.clip && animator.playing) return;
    const bool looping = end == AnimationEnd::Loop;

    // @p clip is the one fading out: the fade turns round where it stands, and the clip goes on from its own position.
    const bool fading = animator.fadeFrom && animator.fadeRemaining > 0.0f && animator.fadeDuration > 0.0f;
    if (fading && clip == animator.fadeFrom && seconds > 0.0f) {
        const float arrived = 1.0f - animator.fadeRemaining / animator.fadeDuration;
        animator.fadeFrom      = animator.clip;
        animator.clip          = clip;
        std::swap(animator.time, animator.fadeTime);
        animator.fadeLooping   = animator.looping;
        animator.looping       = looping;
        animator.fadeDuration  = seconds;
        animator.fadeRemaining = seconds * arrived;
        animator.playing       = true;
        // The fade had not moved yet, so there is nothing to fade from.
        if (animator.fadeRemaining <= 0.0f) {
            animator.fadeFrom     = {};
            animator.fadeTime     = 0.0f;
            animator.fadeDuration = 0.0f;
        }
        return;
    }

    if (!animator.clip || seconds <= 0.0f) {
        // A cut.
        animator.fadeFrom      = {};
        animator.fadeTime      = 0.0f;
        animator.fadeRemaining = 0.0f;
        animator.fadeDuration  = 0.0f;
    } else {
        animator.fadeFrom      = animator.clip;
        animator.fadeTime      = animator.time;
        animator.fadeRemaining = seconds;
        animator.fadeDuration  = seconds;
        animator.fadeLooping   = animator.looping;
    }

    animator.clip    = clip;
    animator.time    = 0.0f;
    animator.looping = looping;
    animator.playing = true;
}

AnimationClipHandle Animator::clipForSpeed(const Animator& animator, float speed) {
    const std::vector<SpeedClip>& clips = animator.speedClips;
    if (clips.empty()) return {};
    const auto isPlaying = [&](const SpeedClip& entry) { return entry.clip == animator.clip; };
    const auto found = std::find_if(clips.begin(), clips.end(), isPlaying);

    // A clip up to the one playing holds until the speed falls SPEED_BAND below its fromSpeed. One after it must be passed by as much.
    const size_t playing = found == clips.end() ? 0 : static_cast<size_t>(found - clips.begin());
    size_t chosen = 0;
    for (size_t i = 1; i < clips.size(); ++i) {
        const float edge = clips[i].fromSpeed * (i <= playing ? 1.0f - SPEED_BAND : 1.0f + SPEED_BAND);
        if (speed >= edge) chosen = i;
    }
    return clips[chosen].clip;
}

} // namespace Vkm::Engine

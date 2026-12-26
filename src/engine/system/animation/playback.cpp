#include "system/animation/playback.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace Vkm::Engine {

HeadMove advanceHead(float& time, float duration, float delta, bool looping) {
    time += delta;
    if (duration <= 0.0f) return HeadMove::On;

    if (looping) {
        const float laps = std::floor(time / duration);
        time -= laps * duration;
        return laps != 0.0f ? HeadMove::Wrapped : HeadMove::On;
    }
    if (time >= duration) {
        time = duration;
        return HeadMove::RanOut;
    }
    if (time < 0.0f) {
        time = 0.0f;
        return HeadMove::RanOut;
    }
    return HeadMove::On;
}

bool rewindSpentHead(float& time, float duration, float delta, bool looping) {
    if (looping || duration <= 0.0f) return false;
    if (delta < 0.0f && time <= 0.0f) {
        time = duration;
        return true;
    }
    if (delta > 0.0f && time >= duration) {
        time = 0.0f;
        return true;
    }
    return false;
}

PlaybackStep advanceHeads(
    const Animator& animator,
    PlaybackHeads& heads,
    float duration,
    float fromDuration,
    float simDelta
) {
    const float delta = simDelta * animator.speed * animator.pace;
    if (heads.playing) rewindSpentHead(heads.time, duration, delta, animator.looping);

    PlaybackStep step{heads.time, heads.time, 0.0f};
    if (heads.playing) {
        const HeadMove move = advanceHead(heads.time, duration, delta, animator.looping);
        if (move == HeadMove::RanOut) heads.playing = false;
        step.to = heads.time;
        // `to` minus `from` is wrong once a loop has wrapped. A clip that stops at its end moved less than `delta`.
        step.travel = animator.looping ? delta : heads.time - step.from;
    }

    // The fade goes on when the playing clip has stopped, or the two would stay mixed. Its clip keeps its own pace.
    if (heads.fadeRemaining > 0.0f) {
        advanceHead(heads.fadeTime, fromDuration, simDelta * animator.speed * animator.fadePace, animator.fadeLooping);
        heads.fadeRemaining -= simDelta;
    }
    return step;
}

PlaybackStep advancePlayback(Animator& animator, float duration, float fromDuration, float simDelta) {
    if (simDelta <= 0.0f) return PlaybackStep{animator.time, animator.time, 0.0f};

    if (animator.playOnStart && !animator.started) {
        animator.started = true;
        animator.playing = true;
    }

    const bool fading = animator.fadeRemaining > 0.0f;
    PlaybackHeads heads = PlaybackHeads::of(animator);
    const PlaybackStep step = advanceHeads(animator, heads, duration, fromDuration, simDelta);

    if (heads.playing)         animator.ended = {};
    else if (animator.playing) animator.ended = animator.clip;

    animator.time          = heads.time;
    animator.playing       = heads.playing;
    animator.fadeTime      = heads.fadeTime;
    animator.fadeRemaining = heads.fadeRemaining;
    if (fading && animator.fadeRemaining <= 0.0f) Animator::endFade(animator);
    return step;
}

void startNextClip(Animator& animator) {
    if (!animator.next || !animator.ended || animator.ended != animator.clip) return;
    const AnimationClipHandle spent = std::exchange(animator.ended, {});
    Animator::crossFadeTo(animator, animator.next, animator.nextFade, AnimationEnd::Loop);
    animator.ledFrom = spent;
}

float overlayWeight(const PoseOverlay& overlay, float seconds) {
    return std::clamp(overlay.weight + overlay.rate * seconds, 0.0f, 1.0f);
}

void advanceOverlays(Animator& animator, float simDelta) {
    if (simDelta <= 0.0f) return;
    for (PoseOverlay& one : animator.overlays) one.weight = overlayWeight(one, simDelta);
    const auto isGone = [](const PoseOverlay& one) { return one.rate < 0.0f && one.weight <= 0.0f; };
    std::vector<PoseOverlay>& overlays = animator.overlays;
    overlays.erase(std::remove_if(overlays.begin(), overlays.end(), isGone), overlays.end());
}

bool crossesMarker(const PlaybackStep& step, float marker, float duration) {
    if (step.travel == 0.0f || duration <= 0.0f) return false;

    if (std::abs(step.travel) >= duration) return true;

    // A move too small for a float would count as a whole lap below.
    if (step.from == step.to) return false;

    if (step.travel > 0.0f) {
        return (step.from < step.to)
            ? (marker > step.from && marker <= step.to)
            : (marker > step.from || marker <= step.to);  // Wrapped.
    }
    return (step.to < step.from)
        ? (marker >= step.to && marker < step.from)
        : (marker >= step.to || marker < step.from);
}

} // namespace Vkm::Engine

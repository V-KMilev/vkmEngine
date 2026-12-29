#pragma once

#include <cstdint>

#include "ecs/component/animation/animator.h"

namespace Vkm::Engine {

/**
 * @brief How far playback moved in one tick.
 *
 * A slow tick can pass whole loops, so `travel` may be longer than the clip.
 */
struct PlaybackStep {
    float from   = 0.0f;
    float to     = 0.0f;  ///< Already wrapped or clamped.
    float travel = 0.0f;  ///< In seconds, negative when it plays backwards.
};

/**
 * @brief What happened to a playback time when it moved.
 */
enum class HeadMove : uint8_t {
    On,       ///< Within the clip.
    Wrapped,  ///< Passed one end of a looping clip and goes on from the other.
    RanOut    ///< Stopped at one end of a clip that does not loop.
};

/**
 * @brief Move a playback time on, and bring it back into the clip's range.
 *
 * @param time     In seconds, changed in place.
 * @param duration The clip's length in seconds. With 0 the time is neither wrapped nor clamped.
 * @param delta    Seconds to move by, negative for backwards.
 * @param looping  Whether the clip starts again at its end.
 * @return What happened to the time.
 */
HeadMove advanceHead(float& time, float duration, float delta, bool looping);

/**
 * @brief Put a playback time back at the other end when nothing is left to play in its direction.
 *
 * Call it before the time moves, and never for the clip being faded out.
 *
 * @param time     In seconds, changed in place.
 * @param duration The clip's length in seconds. With 0 the time stays.
 * @param delta    Seconds it is about to move by, negative for backwards.
 * @param looping  A looping clip always has something left to play.
 * @return Whether the time was put back.
 */
bool rewindSpentHead(float& time, float duration, float delta, bool looping);

/**
 * @brief The parts of an Animator that a tick moves.
 */
struct PlaybackHeads {
    float time          = 0.0f;
    bool  playing       = false;
    float fadeTime      = 0.0f;
    float fadeRemaining = 0.0f;  ///< Seconds. At or below 0 the fade is over.

    /// The values @p animator has now.
    static PlaybackHeads of(const Animator& animator) {
        return {animator.time, animator.playing, animator.fadeTime, animator.fadeRemaining};
    }
};

/**
 * @brief Move @p heads on by @p simDelta, at @p animator's speed and pace.
 *
 * @param animator     Gives the speed and the pace, and whether each clip loops.
 * @param heads        Changed in place.
 * @param duration     The playing clip's length in seconds. With 0 its time is neither wrapped nor clamped.
 * @param fromDuration The same for the clip being faded out.
 * @param simDelta     Seconds of simulation, above 0.
 * @return How far the playing clip moved.
 */
PlaybackStep advanceHeads(
    const Animator& animator,
    PlaybackHeads& heads,
    float duration,
    float fromDuration,
    float simDelta
);

/**
 * @brief Move @p animator on by one tick, with any fade under way.
 *
 * The fade's own length does not depend on the speed. Animator::playOnStart takes effect on the first tick in which time passes.
 *
 * @param animator     Changed in place.
 * @param duration     The playing clip's length in seconds. With 0 its time is neither wrapped nor clamped.
 * @param fromDuration The same for the clip being faded out.
 * @param simDelta     Seconds of simulation. With 0 or less nothing moves.
 * @return How far the playing clip moved.
 */
PlaybackStep advancePlayback(Animator& animator, float duration, float fromDuration, float simDelta);

/**
 * @brief Go on to the clip of Animator::crossFadeThen, once the one before it has run out.
 *
 * Call it before a tick looks up the clips, as it changes which one plays.
 *
 * @param animator Without a next clip, or before its clip has run out, nothing changes.
 */
void startNextClip(Animator& animator);

/**
 * @brief How much of its clip's pose an overlay gives the bones @p seconds after the last tick (PoseOverlay::rate).
 *
 * @param overlay As the last tick left it.
 * @param seconds Seconds of simulation, 0 for the tick itself.
 * @return From 0 to 1.
 */
float overlayWeight(const PoseOverlay& overlay, float seconds);

/**
 * @brief Move the fades of @p animator's overlays on by one tick, and forget those that have faded out.
 *
 * @param animator Changed in place.
 * @param simDelta Seconds of simulation. With 0 or less nothing moves.
 */
void advanceOverlays(Animator& animator, float simDelta);

/**
 * @brief Whether @p step passed the marker at time @p marker.
 *
 * A marker that it stops on counts, one that it starts on does not.
 *
 * @param step     How far playback moved.
 * @param marker   Seconds from the start of the clip.
 * @param duration The clip's length in seconds. With 0 no marker is passed.
 * @return True when the marker was passed.
 */
bool crossesMarker(const PlaybackStep& step, float marker, float duration);

} // namespace Vkm::Engine

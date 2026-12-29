#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/reflect/reflect.h"

#include "ecs/component/animation/animation.h"
#include "ecs/component/animation/animation_end.h"
#include "ecs/component/physics/stance.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/bone_pose.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/**
 * @brief A change to one bone on top of the clip, in the rig's model space.
 *
 * Never saved.
 */
struct BoneAdjust {
    int32_t   bone     = -1;                     ///< An index in the rig. Out of range changes nothing.
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};  ///< About the bone's origin.
    glm::vec3 offset{0.0f};                      ///< Added to the bone's origin.
    float     scale    = 1.0f;                   ///< Also scales the bones below. Exactly 0 leaves no orientation to read.
    bool      absolute = false;                  ///< `rotation` replaces the clip's orientation instead of adding to it.
    float     weight   = 1.0f;                   ///< How much of the change the bone takes, from 0, the clip's pose, to 1, all of it.

    /**
     * @brief The turn that points a bone along a direction, from its bind pose: an arm aimed, a head that looks.
     *
     * It replaces the clip's.
     *
     * @param rig    The bone's rig.
     * @param bone   Its index. Out of range gives an adjust that changes nothing.
     * @param tip    The bone below whose origin the line from @p bone goes, such as the forearm of an upper arm.
     * @param toward In the axes of the rig's entity, of any length but zero.
     * @return An absolute adjust of @p bone.
     */
    static BoneAdjust aimed(const SkeletonAsset& rig, int32_t bone, int32_t tip, const glm::vec3& toward);
};

/// A clip whose first frame lies over what an Animator plays (Animator::overlay).
struct PoseOverlay {
    AnimationClipHandle clip;
    float               weight = 0.0f;  ///< How much of the clip's pose its bones take, from 0 to 1.
    float               rate   = 0.0f;  ///< What `weight` changes by in a second of simulation. Negative while it fades out.
};

/// A clip that an Animator plays in a stance from a given speed up, until the next clip's of that stance.
struct SpeedClip {
    AssetRef<AnimationClipAsset> clip;
    float                        fromSpeed    = 0.0f;
    Stance                       stance       = Stance::Standing;
    float                        naturalSpeed = 0.0f;
};

/**
 * @brief Plays clips on a rig: it holds the skeleton, the clip and the position in the clip.
 *
 * A character has one, on the entity of its rig.
 */
struct Animator {
    static constexpr float SPEED_BAND = 0.15f;  ///< How far past a clip's fromSpeed the speed must go before the clip changes, as a share of fromSpeed.

    AssetRef<SkeletonAsset>      skeleton;
    AssetRef<AnimationClipAsset> clip;
    std::vector<SpeedClip>       speedClips;

    float time    = 0.0f;  ///< In seconds. Not saved.
    float speed   = 1.0f;
    float pace    = 1.0f;  ///< Multiplies `speed`: playBySpeed sets it so the feet keep pace, playAnimation so a clip lasts as asked, and crossFadeTo puts it back to 1 for another clip. Not saved.
    bool  looping = true;

    bool playOnStart = true;

    bool playing = false;  ///< Not saved.

    AnimationClipHandle ended;  ///< The clip that has run out and stands at its last pose, as the last tick left it. Empty while one plays. Not saved.

    AnimationClipHandle next;             ///< The clip that crossFadeThen() goes on to as `clip` runs out. Empty without one. Not saved.
    float               nextFade = 0.0f;  ///< How long the fade into it takes, in seconds of simulation time.
    AnimationClipHandle ledFrom;          ///< The clip that ran out into the one playing. Empty once another was asked for. Not saved.

    bool started = false;  ///< Whether playOnStart has started it. Not saved.

    AnimationClipHandle fadeFrom;              ///< The clip fading out. Empty without a fade, and while fadePose fades out.
    float               fadeTime      = 0.0f;  ///< The position in fadeFrom, in seconds.
    float               fadeRemaining = 0.0f;  ///< In seconds of simulation time.
    float               fadeDuration  = 0.0f;  ///< The whole fade, in seconds.

    bool                fadeLooping   = true;  ///< What `looping` was for fadeFrom.
    float               fadePace      = 1.0f;  ///< What `pace` was for fadeFrom, which it plays on at.

    std::vector<BonePose> fadePose;   ///< The held pose fading out, each bone's relative to its parent, when the fade came in the middle of another.
    std::vector<BonePose> shownPose;  ///< What the last tick of a fade showed, before `adjust`. The animation system writes it.

    std::vector<PoseOverlay> overlays;  ///< What overlay() has put on, those fading out among them. Not saved.

    std::vector<BoneAdjust> adjust;  ///< Applied in order, after `overlays`. Not saved, and never cleared by the engine.

    /**
     * @brief Start playing a clip, and fade out of the one that is playing.
     *
     * Going back to the clip that is fading out turns the fade round. Any other clip in the middle of a fade fades from the pose shown, so the pose never jumps.
     *
     * @param animator The Animator to change. Its pace goes back to 1 when @p clip is another.
     * @param clip     Nothing changes when it is playing already, or when it has run out and @p end is Hold: set `playing` to play it again.
     * @param seconds  Simulation time. Zero or less is a cut.
     * @param end      What @p clip does at its end.
     */
    static void crossFadeTo(Animator& animator, AnimationClipHandle clip, float seconds, AnimationEnd end);

    /**
     * @brief Play a clip once, and as it runs out fade into another, which repeats.
     *
     * Asked for again it goes on, also with @p next, until crossFadeTo() has asked for a clip in between. To play it again for each press of a key, ask for @p next by crossFadeTo() first.
     *
     * @param animator The Animator to change.
     * @param clip     Faded to as by crossFadeTo().
     * @param next     Plays at a pace of 1.
     * @param seconds  How long each of the two fades takes, of simulation time. Zero or less is a cut.
     */
    static void crossFadeThen(Animator& animator, AnimationClipHandle clip, AnimationClipHandle next, float seconds);

    /// End the fade that @p animator is in, if any, so that `clip` shows alone.
    static void endFade(Animator& animator);

    /**
     * @brief Lay the pose of a clip's first frame over whatever the Animator plays, on the bones that the clip turns.
     *
     * The other bones, and every bone's place and scale, stay the playing clip's.
     *
     * The topmost of those bones keep their turn in the rig's space, so arms that hold something stay level on a body that leans, and the bones below follow them by the clip's own turns. Asked for again, it goes on, so a behavior can ask in every tick.
     *
     * @param animator The Animator to change.
     * @param clip     Fades in while any other overlay fades out. A null handle fades out all.
     * @param seconds  How long a whole fade takes, of simulation time. Zero or less is a cut.
     */
    static void overlay(Animator& animator, AnimationClipHandle clip, float seconds);

    /**
     * @brief The speed clip of a stance that suits a speed, SPEED_BAND past the boundaries.
     *
     * @param animator Its `clip` is the one that is playing.
     * @param speed    In the unit of SpeedClip::fromSpeed.
     * @param stance   Only its clips are chosen from.
     * @return The entry in speedClips, or null when none has @p stance.
     */
    static const SpeedClip* speedClipFor(
        const Animator& animator,
        float speed,
        Stance stance = Stance::Standing
    );

    /**
     * @brief The pace at which a speed clip's feet keep up with a character.
     *
     * @param entry Moves at its naturalSpeed at a pace of 1.
     * @param speed The character's, in the unit of SpeedClip::naturalSpeed.
     * @return @p speed over naturalSpeed, from 0 up to MAX_PLAY_SPEED, or 1 for an entry without a naturalSpeed.
     */
    static float paceFor(const SpeedClip& entry, float speed);
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::SpeedClip)
    VKM_F(clip)
    VKM_F(fromSpeed, 0.0f, 100.0f, "Played from this speed up, until the next clip's of its stance")
    VKM_F(stance, "Played only while the character holds itself so")
    VKM_F(naturalSpeed, 0.0f, 100.0f, "How fast the clip carries the character at its own rate, so playBySpeed matches the feet; 0 plays it at the Animator's speed")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::Animator)
    VKM_F(skeleton, "The rig it poses; none poses nothing")
    VKM_F(clip, "The clip playing on it; none holds the bind pose")
    VKM_F(speedClips, "Clips played by how fast the character goes, each stance's slowest first: idle, walk, run")
    VKM_F(speed, -MAX_PLAY_SPEED, MAX_PLAY_SPEED, "Multiplies the simulation's time")
    VKM_F(playOnStart, "Starts by itself on Play, never while a scene is only open")
    VKM_F(looping, "Wraps at the clip's end rather than stopping")
VKM_REFLECT_END()

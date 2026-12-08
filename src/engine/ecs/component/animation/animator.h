#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/reflect/reflect.h"

#include "ecs/component/animation/animation.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/**
 * @brief A change to one bone on top of the clip, in the rig's model space. Never saved.
 */
struct BoneAdjust {
    int32_t   bone     = -1;                     ///< An index in the rig. Out of range changes nothing.
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};  ///< About the bone's origin.
    glm::vec3 offset{0.0f};                      ///< Added to the bone's origin.
    float     scale    = 1.0f;                   ///< Also scales the bones below. Exactly 0 leaves no orientation to read.
    bool      absolute = false;                  ///< `rotation` replaces the clip's orientation instead of adding to it.
};

/// What a clip started by crossFadeTo() does at its end.
enum class AnimationEnd : uint8_t {
    Loop,
    Hold   ///< It stops on its last pose.
};

/// A clip that an Animator plays from a given speed up, until the next clip's.
struct SpeedClip {
    AssetRef<AnimationClipAsset> clip;
    float                        fromSpeed = 0.0f;
};

/**
 * @brief Plays clips on a rig: it holds the skeleton, the clip and the position in the clip. A character has one, on the entity of its rig.
 */
struct Animator {
    static constexpr float SPEED_BAND = 0.15f;  ///< How far past a clip's fromSpeed the speed must go before the clip changes, as a share of fromSpeed.

    AssetRef<SkeletonAsset>      skeleton;
    AssetRef<AnimationClipAsset> clip;
    std::vector<SpeedClip>       speedClips;

    float time    = 0.0f;  ///< In seconds. Not saved.
    float speed   = 1.0f;
    bool  looping = true;

    bool playOnStart = true;

    bool playing = false;  ///< Not saved.

    bool started = false;  ///< Whether playOnStart has started it. Not saved.

    AnimationClipHandle fadeFrom;              ///< The clip fading out. Empty without a fade.
    float               fadeTime      = 0.0f;  ///< The position in fadeFrom, in seconds.
    float               fadeRemaining = 0.0f;  ///< In seconds of simulation time.
    float               fadeDuration  = 0.0f;  ///< The whole fade, in seconds.

    bool                fadeLooping   = true;  ///< What `looping` was for fadeFrom.

    std::vector<BoneAdjust> adjust;  ///< Applied in order. Not saved, and never cleared by the engine.

    /**
     * @brief Start playing a clip, and fade out of the one that is playing.
     *
     * Going back to the clip that is fading out turns the fade round. Any other clip drops it at once, so the pose jumps.
     *
     * @param animator The Animator to change.
     * @param clip     Nothing changes when it is playing already.
     * @param seconds  Simulation time. Zero or less is a cut.
     * @param end      What @p clip does at its end.
     */
    static void crossFadeTo(Animator& animator, AnimationClipHandle clip, float seconds, AnimationEnd end);

    /**
     * @brief The clip in speedClips that suits a speed, SPEED_BAND past the boundaries.
     *
     * @param animator Its `clip` is the one that is playing.
     * @param speed    In the unit of SpeedClip::fromSpeed.
     * @return The clip, or none when speedClips is empty.
     */
    static AnimationClipHandle clipForSpeed(const Animator& animator, float speed);
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::SpeedClip)
    VKM_F(clip)
    VKM_F(fromSpeed, 0.0f, 100.0f, "Played from this speed up, until the next clip's")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::Animator)
    VKM_F(skeleton, "The rig it poses; none poses nothing")
    VKM_F(clip, "The clip playing on it; none holds the bind pose")
    VKM_F(speedClips, "Clips played by how fast the character goes, slowest first: idle, walk, run")
    VKM_F(speed, -MAX_PLAY_SPEED, MAX_PLAY_SPEED, "Multiplies the simulation's time")
    VKM_F(playOnStart, "Starts by itself on Play, never while a scene is only open")
    VKM_F(looping, "Wraps at the clip's end rather than stopping")
VKM_REFLECT_END()

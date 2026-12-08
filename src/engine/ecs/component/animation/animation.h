#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <type_traits>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/easing.h"
#include "base/reflect/reflect.h"

namespace Vkm::Engine {

inline constexpr float MAX_PLAY_SPEED = 10.0f;  ///< The fastest an animation or a clip plays, as a factor of its own speed.

/**
 * @brief One key of a track: the value at a time.
 *
 * @tparam T The track's value type.
 */
template<typename T>
struct Keyframe {
    float t = 0.0f;
    T     v{};
};

/**
 * @brief Keyframes of type T in order of time, with an easing curve between them.
 *
 * Call sort() after writing to `keyframes` directly.
 *
 * @tparam T A type that glm::mix accepts, or glm::quat.
 */
template<typename T>
struct AnimationTrack {
    Math::Easing             easing = Math::Easing::Linear;
    std::vector<Keyframe<T>> keyframes;

    /**
     * @brief Add a keyframe, after any that is already at that time.
     *
     * @param time  In the track's unit, usually seconds.
     * @param value The value at that time.
     * @return The index of the new keyframe.
     */
    size_t addKeyframe(float time, const T& value) {
        const auto later = [](float at, const Keyframe<T>& key) { return at < key.t; };
        const auto it = std::upper_bound(keyframes.begin(), keyframes.end(), time, later);
        return static_cast<size_t>(keyframes.insert(it, Keyframe<T>{time, value}) - keyframes.begin());
    }

    /**
     * @brief Set the value at a time, in place of a keyframe at that very time.
     *
     * @param time  In the track's unit, usually seconds.
     * @param value The value at that time.
     */
    void setKeyframe(float time, const T& value) {
        for (Keyframe<T>& key : keyframes) {
            if (key.t == time) {
                key.v = value;
                return;
            }
        }
        addKeyframe(time, value);
    }

    /**
     * @brief Remove a keyframe.
     *
     * @param index Out of range changes nothing.
     */
    void removeKeyframe(size_t index) {
        if (index >= keyframes.size()) return;
        keyframes.erase(keyframes.begin() + static_cast<std::ptrdiff_t>(index));
    }

    /**
     * @brief Move a keyframe to another time.
     *
     * @param index Out of range changes nothing.
     * @param time  In the track's unit, usually seconds.
     * @return Its new index, as the track stays sorted.
     */
    size_t setKeyframeTime(size_t index, float time) {
        if (index >= keyframes.size()) return index;
        const T value = keyframes[index].v;
        removeKeyframe(index);
        return addKeyframe(time, value);
    }

    /**
     * @brief Put the keys in order of time.
     *
     * Reading a track from a file does this.
     */
    void sort() {
        const auto earlier = [](const Keyframe<T>& a, const Keyframe<T>& b) { return a.t < b.t; };
        std::stable_sort(keyframes.begin(), keyframes.end(), earlier);
    }

    /**
     * @brief The eased value of the track at a time.
     *
     * @param time In the track's unit. Past the first or the last keyframe, the value is that keyframe's.
     * @return The value, or T{} for an empty track.
     */
    T valueAt(float time) const {
        if (keyframes.empty()) return T{};
        if (keyframes.size() == 1) return keyframes.front().v;

        if (time <= keyframes.front().t) return keyframes.front().v;
        if (time >= keyframes.back().t) return keyframes.back().v;

        const auto later = [](float at, const Keyframe<T>& key) { return at < key.t; };
        const auto next  = std::upper_bound(keyframes.begin(), keyframes.end(), time, later);
        const auto prev  = next - 1;

        const float segment = next->t - prev->t;
        if (segment <= 0.0f) return prev->v;

        const float eased = Math::easingFunction(easing)((time - prev->t) / segment);
        return interpolate(prev->v, next->v, eased);
    }

    /**
     * @brief The length of the track.
     *
     * @return The last keyframe's time, or 0 for an empty track.
     */
    float duration() const { return keyframes.empty() ? 0.0f : keyframes.back().t; }

    /**
     * @brief The value between two others: slerp for a quaternion, linear for every other type.
     *
     * @param a The value at 0.
     * @param b The value at 1.
     * @param t The eased position. It leaves 0 to 1 where the easing overshoots.
     * @return The value there.
     */
    static T interpolate(const T& a, const T& b, float t) {
        if constexpr (std::is_same_v<T, glm::quat>) {
            return glm::slerp(a, b, t);
        } else {
            return glm::mix(a, b, t);
        }
    }
};

/**
 * @brief An animation that moves, turns and scales its entity.
 */
struct Animation {
    AnimationTrack<glm::vec3> position;
    AnimationTrack<glm::quat> rotation;
    AnimationTrack<glm::vec3> scale;

    float length  = 0.0f;
    float time    = 0.0f;  ///< In seconds. Not saved. A jump of a Kinematic body needs Rigidbody::markTeleport.
    float speed   = 1.0f;
    bool  looping = true;

    bool playOnStart = true;

    bool playing = false;  ///< Not saved.

    bool started = false;  ///< Whether playOnStart has started it. Not saved.

    /**
     * @brief How long the animation is: its last keyframe, or @ref length if that is greater.
     *
     * @param animation The animation to measure.
     * @return The length in seconds.
     */
    static float computeDuration(const Animation& animation) {
        return std::max({
            animation.position.duration(),
            animation.rotation.duration(),
            animation.scale.duration(),
            animation.length
        });
    }
};

} // namespace Vkm::Engine

VKM_REFLECT_TEMPLATE(::Vkm::Engine::Keyframe, )
    VKM_F(t, "Its time, in the unit the track is read at: mostly seconds")
    VKM_F(v, "The value at that time")
VKM_REFLECT_END()

VKM_REFLECT_TEMPLATE(
    ::Vkm::Engine::AnimationTrack,
    static void fieldsRead(::Vkm::Engine::AnimationTrack<T>& track) { track.sort(); }
)
    VKM_F(easing, "The curve each segment between two keys eases through")
    VKM_F(keyframes, "Its keys, in time order; two at one time keep the order they were added in")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::Animation)
    VKM_F(position, "Keys where its Transform stands")
    VKM_F(rotation, "Keys how its Transform turns")
    VKM_F(scale, "Keys its Transform's size")
    VKM_F(length, 0.0f, 100000.0f, "Seconds it runs at least; 0 runs to its last key")
    VKM_F(speed, 0.0f, MAX_PLAY_SPEED, "Multiplies the simulation's time")
    VKM_F(looping, "Wraps at its end rather than stopping")
    VKM_F(playOnStart, "Starts by itself on Play, never while a scene is only open")
VKM_REFLECT_END()

#pragma once

#include <algorithm>
#include <vector>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine::Math {

/**
 * @brief The value of some keys at a time, in a straight line between two keys.
 *
 * Past the first or the last key, it is the value of that key.
 *
 * @tparam Key   Has a `time`.
 * @tparam Value What glm::mix can blend.
 * @tparam Read  Takes const Key&, returns Value.
 * @param keys  In any order. Of several at the same time, the last one listed holds from then on.
 * @param t     The time, in the units of the keys.
 * @param none  The result when there are no keys.
 * @param value Callable as Value(const Key&).
 * @return The value there.
 */
template <typename Key, typename Value, typename Read>
Value sampleKeys(const std::vector<Key>& keys, float t, const Value& none, Read&& value) {
    const Key* below = nullptr;
    const Key* above = nullptr;
    for (const Key& key : keys) {
        if (key.time <= t && (!below || key.time >= below->time)) below = &key;
        if (key.time >= t && (!above || key.time < above->time)) above = &key;
    }
    if (!below && !above) return none;
    if (!below) return value(*above);
    if (!above || above->time <= below->time) return value(*below);
    return glm::mix(value(*below), value(*above), (t - below->time) / (above->time - below->time));
}

/**
 * @brief One key of a Curve: its value at a time between 0 and 1.
 */
struct CurveKey {
    float time  = 0.0f;
    float value = 1.0f;
};

/**
 * @brief A value that changes over a span from 0 to 1, such as a particle's life.
 *
 * Without keys it is 1 everywhere.
 */
struct Curve {
    std::vector<CurveKey> keys;

    /**
     * @brief The value at a point of the span.
     *
     * @param t 0 to 1.
     * @return The value there.
     */
    float at(float t) const {
        return sampleKeys(keys, t, 1.0f, [](const CurveKey& key) { return key.value; });
    }
};

/**
 * @brief One key of a Gradient: its color at a time between 0 and 1.
 */
struct GradientKey {
    float     time = 0.0f;
    glm::vec4 color{1.0f};
};

/**
 * @brief A color that changes over a span from 0 to 1, blended in linear RGBA.
 *
 * Without keys it is white everywhere.
 */
struct Gradient {
    std::vector<GradientKey> keys;

    /**
     * @brief The color at a point of the span.
     *
     * @param t 0 to 1.
     * @return The color there.
     */
    glm::vec4 at(float t) const {
        return sampleKeys(keys, t, glm::vec4(1.0f), [](const GradientKey& key) { return key.color; });
    }
};

} // namespace Vkm::Engine::Math

VKM_REFLECT_BEGIN(::Vkm::Engine::Math::CurveKey)
    VKM_F(time)
    VKM_F(value)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::Math::Curve)
    VKM_F(keys)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::Math::GradientKey)
    VKM_F(time)
    VKM_F(color)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::Math::Gradient)
    VKM_F(keys)
VKM_REFLECT_END()

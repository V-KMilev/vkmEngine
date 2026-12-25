#pragma once

#include "base/reflect/reflect.h"
#include "base/math/random.h"

namespace Vkm::Engine::Math {

/**
 * @brief A range from which a value is drawn, every value as likely as another.
 */
struct FloatRange {
    float min = 0.0f;
    float max = 0.0f;

    /**
     * @brief Draw one value from the range.
     *
     * @param rng Left as it was when min and max are equal.
     * @return A value in [min, max].
     */
    float draw(Rng& rng) const { return min == max ? min : rng.nextFloat(min, max); }
};

} // namespace Vkm::Engine::Math

VKM_REFLECT_BEGIN(::Vkm::Engine::Math::FloatRange)
    VKM_F(min)
    VKM_F(max)
VKM_REFLECT_END()

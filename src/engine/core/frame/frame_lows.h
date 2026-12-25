#pragma once

#include <cstddef>

namespace Vkm::Engine {

constexpr size_t LOW1_PER  = 100;   ///< The 1% low is the mean of the slowest frame in each this many.
constexpr size_t LOW01_PER = 1000;  ///< The 0.1% low is the mean of the slowest frame in each this many.

/**
 * @brief The mean time of the slowest frames in a run, one for each @p per frames and at least one.
 *
 * @param first The first frame's time, in any unit. The run is reordered.
 * @param last  One past the last frame's time. The run holds at least one frame.
 * @param per   LOW1_PER for the 1% low, LOW01_PER for the 0.1% low.
 * @return The mean, in the frames' unit.
 */
double meanOfSlowest(float* first, float* last, size_t per);

} // namespace Vkm::Engine

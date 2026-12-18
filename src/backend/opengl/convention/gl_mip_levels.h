#pragma once

#include <algorithm>
#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief How many levels a chain halving from @p width x @p height holds while its shorter edge is @p shortest texels or more.
 *
 * @param width    Level 0's width in texels.
 * @param height   Level 0's height in texels.
 * @param shortest The last level's shorter edge at the least: 2 for a chain read at every level, more for one whose last level is a share of the screen.
 * @return At least 1.
 */
inline uint32_t mipLevelsDownTo(uint32_t width, uint32_t height, uint32_t shortest) {
    const uint32_t shorter = std::max(std::min(width, height), 1u);
    uint32_t levels = 1;
    while ((shorter >> levels) >= shortest) ++levels;
    return levels;
}

} // namespace Vkm::Engine

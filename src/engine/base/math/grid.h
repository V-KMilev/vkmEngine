#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <glm/glm.hpp>

namespace Vkm::Engine::Math {

/**
 * @brief The size of a grid, as close to the one asked for as its limits allow.
 *
 * @param asked     The cells wanted along X, Y and Z.
 * @param lowest    The fewest cells along an axis. 0 lets an axis be empty.
 * @param highest   The most cells along an axis.
 * @param mostCells The most cells in the whole grid, passed only when the fewest along every axis are more.
 * @return The cells along X, Y and Z.
 */
inline glm::uvec3 fitGrid(const glm::uvec3& asked, uint32_t lowest, uint32_t highest, double mostCells) {
    glm::uvec3 dims    = glm::clamp(asked, glm::uvec3(lowest), glm::uvec3(highest));
    const double count = static_cast<double>(dims.x) * dims.y * dims.z;
    if (count <= mostCells) return dims;

    const uint32_t floorAxis = std::max(lowest, 1u);
    const double scale = std::cbrt(mostCells / count);
    for (int axis = 0; axis < 3; ++axis) {
        const auto scaled = static_cast<uint32_t>(std::floor(dims[axis] * scale));
        dims[axis] = std::max(scaled, floorAxis);
    }
    const auto cells = [&] { return static_cast<double>(dims.x) * dims.y * dims.z; };
    while (cells() > mostCells) {
        int widest = 0;
        for (int axis = 1; axis < 3; ++axis) {
            if (dims[axis] > dims[widest]) widest = axis;
        }
        if (dims[widest] <= floorAxis) break;
        --dims[widest];
    }
    return dims;
}

} // namespace Vkm::Engine::Math

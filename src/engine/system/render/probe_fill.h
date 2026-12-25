#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

namespace Vkm::Engine {

/// How one refused probe is repaired: a blend of trusted probes.
struct ProbeFill {
    uint32_t cell;  ///< The refused probe, X fastest.

    std::vector<std::pair<uint32_t, float>> sources;  ///< The trusted probes it blends, X fastest, and their weights, which sum to one.
};

/**
 * @brief Finds how every refused probe is repaired from the trusted probes around it.
 *
 * A probe inside a wall captures the far room, which trilinear filtering would leak, so the grid is repaired before anything samples it. Each fill depends only on which probes were trusted, so a grid judged once is repaired alike whatever light a bake gives it.
 *
 * @param trusted The verdict per cell, X fastest; anything but one for each probe of @p grid finds nothing.
 * @param grid    Probe counts per axis.
 * @return        A fill per refused probe, in cell order; none when nothing was trusted.
 */
std::vector<ProbeFill> probeFillWeights(const std::vector<bool>& trusted, const glm::uvec3& grid);

} // namespace Vkm::Engine

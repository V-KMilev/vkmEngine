#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include <glm/fwd.hpp>
#include <glm/vec4.hpp>

namespace Vkm::Engine {

struct ProbeWalls;

/// How one refused probe is repaired: a blend of trusted probes.
struct ProbeFill {
    uint32_t cell;  ///< The refused probe, X fastest.

    std::vector<std::pair<uint32_t, float>> sources;  ///< The trusted probes it blends, X fastest, and their weights, which sum to one.
};

/**
 * @brief Finds how every refused probe is repaired from the trusted probes around it.
 *
 * A probe inside a wall captures the far room, which trilinear filtering would leak, so the grid is repaired before anything samples it. A fill takes from each neighbor as much as the way to it is open, and light through a wall only when nothing else reaches the probe. Each depends only on what the bake judged, so a grid judged once is repaired alike whatever light a bake gives it.
 *
 * @param trusted The verdict per cell, X fastest; anything but one for each probe of @p grid finds nothing.
 * @param walls   As probeWalls() finds them for the same verdicts.
 * @param grid    Probe counts per axis.
 * @return        A fill per refused probe, in cell order; none when nothing was trusted.
 */
std::vector<ProbeFill> probeFillWeights(
    const std::vector<bool>& trusted,
    const std::vector<ProbeWalls>& walls,
    const glm::uvec3& grid
);

/**
 * @brief Lays the walls out for a look-up, by cell.
 *
 * A probe that is filled from one other holds that one's light, as a probe under the ground does that of the probe above it. So the ways beside it take the walls of the ways beside its source. An axis along which each probe of a cell then holds the light of the next has none, as walls there part nothing, and a look-up costs less without them. Of the walls along one axis of a cell, the one that parts most says where they stand.
 *
 * @param walls As probeWalls() found them.
 * @param fills As probeFillWeights() found them for these walls.
 * @param grid  Probe counts per axis.
 * @return      Per cell, named by its least probe, as the IrradianceWallBlock of shaders/opengl/include/irradiance_volume.glsl holds them.
 */
std::vector<glm::uvec4> wallsByCell(
    const std::vector<ProbeWalls>& walls,
    const std::vector<ProbeFill>& fills,
    const glm::uvec3& grid
);

} // namespace Vkm::Engine

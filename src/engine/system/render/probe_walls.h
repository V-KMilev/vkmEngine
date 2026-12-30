#pragma once

#include <vector>

#include <glm/fwd.hpp>
#include <glm/gtc/type_precision.hpp>
#include <glm/vec3.hpp>

namespace Vkm::Engine {

/**
 * @brief The farthest wall that one probe of a grid sees on the way to each of its neighbors, along X, Y and Z.
 */
struct ProbeSight {
    glm::vec3 ahead{0.0f};         ///< Where it stands on the way to the next one, as a share of that way.
    glm::vec3 behind{0.0f};        ///< The same on the way to the one before.
    glm::vec3 closesAhead{0.0f};   ///< How much of the way's width is held back there, by it and by what stands before it: 0 with no wall in sight, 1 when it shuts the probe in.
    glm::vec3 closesBehind{0.0f};
};

/**
 * @brief The walls on the ways from one probe of a grid to the next ones along X, Y and Z.
 */
struct ProbeWalls {
    glm::u8vec3 place{0};   ///< Where each stands, from 0 at the probe to 255 at the next one.
    glm::u8vec3 closes{0};  ///< How sharply it parts the light of its two sides: from 0, where the two blend over the whole way, to 255, where each keeps its own up to the wall.
};

/**
 * @brief Finds the walls that stand between the probes of a grid.
 *
 * A wall stands in the middle of what the probes at the two ends of a way see, or just behind its face when one alone sees it. It parts the light of its sides the more sharply, the more of the way it holds back from the probe that is shut in more, and what holds back little is no wall. Where that is nearly all, the two sides blend within the thickness of the wall, so that no surface beside it shows it, and a floor that goes on through a door has no step. A wall that leans out of line by more than it is thick leaves its way open, as no one place parts its two sides.
 *
 * @param sights What each probe sees, X fastest.
 * @param grid   Probe counts per axis.
 * @return       Per probe.
 */
std::vector<ProbeWalls> probeWalls(const std::vector<ProbeSight>& sights, const glm::uvec3& grid);

} // namespace Vkm::Engine

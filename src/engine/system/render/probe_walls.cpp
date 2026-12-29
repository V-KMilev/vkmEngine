#include "system/render/probe_walls.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

namespace Vkm::Engine {

namespace {

// The wall between two probes along one axis, from the sights of the first ahead and of the second behind.
void closeWay(ProbeWalls& walls, const ProbeSight& first, const ProbeSight& second, int axis) {
    constexpr float STEPS = 255.0f;
    constexpr float THIN  = 3.0f / STEPS;  // The least that a wall is thick, so that a pixel shaded somewhat behind its face is still on the side of the probe that sees it.
    constexpr float LEAST = 0.25f;         // What holds back less of a way is a post or a crate, and no wall.
    const float held = std::max(first.closesAhead[axis], second.closesBehind[axis]);
    if (held < LEAST) return;

    const bool  firstSees  = first.closesAhead[axis] > 0.0f;
    const bool  secondSees = second.closesBehind[axis] > 0.0f;
    const float front      = first.ahead[axis];
    const float back       = 1.0f - second.behind[axis];
    float place    = 0.5f * (front + back);
    float halfDeep = 0.0f;
    if (!secondSees) {
        place = std::min(front + THIN, 1.0f);
    } else if (!firstSees) {
        place = std::max(back - THIN, 0.0f);
    } else {
        if (front > back + THIN) return;
        halfDeep = std::max(0.5f * (back - front) - THIN, 0.0f);
    }
    // How far beside the wall its two sides blend, as a share of the way to either probe.
    const float open  = 1.0f - held;
    const float blend = std::max(open * open * open * open, halfDeep / std::max(place, 1.0f - place));
    walls.place[axis]  = static_cast<uint8_t>(std::round(STEPS * place));
    walls.closes[axis] = static_cast<uint8_t>(std::round(STEPS * (1.0f - blend)));
}

} // namespace

std::vector<ProbeWalls> probeWalls(const std::vector<ProbeSight>& sights, const glm::uvec3& grid) {
    std::vector<ProbeWalls> walls(sights.size());
    size_t stride = 1;
    for (int axis = 0; axis < 3; ++axis) {
        for (size_t cell = 0; cell < sights.size(); ++cell) {
            const bool hasNext = cell / stride % grid[axis] + 1 < grid[axis];
            if (hasNext) closeWay(walls[cell], sights[cell], sights[cell + stride], axis);
        }
        stride *= grid[axis];
    }
    return walls;
}

} // namespace Vkm::Engine

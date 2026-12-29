#include "play/ground.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>

#include "ecs/entity.h"
#include "ecs/scene.h"
#include "system/physics/query.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

namespace {

constexpr float CELL  = 0.35f;   ///< The side of a cell, in meters.
constexpr int   WIDE  = 114;     ///< Cells along X, for the yard's 40 m.
constexpr int   DEEP  = 86;      ///< Cells along Z, for its 30 m.
constexpr float GIRTH = 0.36f;   ///< A player's radius, and some room.
constexpr float STEP  = 0.35f;   ///< How much higher or lower the next cell can be: less than what a player climbs.

constexpr float BODY[] = {0.75f, 1.1f, 1.45f};  ///< The middles of the balls that a player's body fills, above the ground.

} // namespace

Ground::Ground(Scene& scene) : m_points(static_cast<size_t>(WIDE * DEEP)) {
    QueryFilter still;
    still.hitDynamic = false;
    std::vector<EntityId> found;
    for (int cell = 0; cell < WIDE * DEEP; ++cell) {
        const float x = CELL * (static_cast<float>(cell % WIDE - WIDE / 2) + 0.5f);
        const float z = CELL * (static_cast<float>(cell / WIDE - DEEP / 2) + 0.5f);
        const std::optional<RayHit> ground = raycast(scene, {x, 2.0f, z}, {0.0f, -1.0f, 0.0f}, 5.0f, still);
        const bool stands = ground && std::none_of(std::begin(BODY), std::end(BODY), [&](float height) {
            overlapSphere(scene, ground->point + glm::vec3(0.0f, height, 0.0f), GIRTH, found, still);
            return !found.empty();
        });
        if (stands) m_points[static_cast<size_t>(cell)] = ground->point;
    }
}

void Ground::forNeighbors(int cell, const std::function<void(int)>& each) const {
    const auto isOn = [&](int x, int z) {
        if (x < 0 || z < 0 || x >= WIDE || z >= DEEP) return false;
        const std::optional<glm::vec3>& point = m_points[static_cast<size_t>(z * WIDE + x)];
        return point && std::abs(point->y - m_points[static_cast<size_t>(cell)]->y) < STEP;
    };
    const int x = cell % WIDE;
    const int z = cell / WIDE;
    for (const int dz : {-1, 0, 1}) {
        for (const int dx : {-1, 0, 1}) {
            // Aslant only past two that are free too, or the player would run into a corner.
            if ((dx || dz) && isOn(x + dx, z + dz) && isOn(x + dx, z) && isOn(x, z + dz)) each((z + dz) * WIDE + x + dx);
        }
    }
}

std::vector<glm::vec3> Ground::way(const glm::vec3& from, const glm::vec3& to) const {
    const auto pointOf = [&](int cell) { return *m_points[static_cast<size_t>(cell)]; };
    int start = -1;
    for (int cell = 0; cell < WIDE * DEEP; ++cell) {
        if (!m_points[static_cast<size_t>(cell)]) continue;
        if (start < 0 || glm::distance(pointOf(cell), from) < glm::distance(pointOf(start), from)) start = cell;
    }
    REQUIRE(start >= 0);

    // Out from the start over every cell that can be reached, each with the one it was reached from.
    std::vector<int> before(m_points.size(), -1);
    std::vector<int> open = {start};
    int end = start;
    before[static_cast<size_t>(start)] = start;
    for (size_t i = 0; i < open.size(); ++i) {
        const int cell = open[i];
        if (glm::distance(pointOf(cell), to) < glm::distance(pointOf(end), to)) end = cell;
        forNeighbors(cell, [&](int beside) {
            if (before[static_cast<size_t>(beside)] >= 0) return;
            before[static_cast<size_t>(beside)] = cell;
            open.push_back(beside);
        });
    }
    std::vector<glm::vec3> points;
    for (int cell = end; cell != start; cell = before[static_cast<size_t>(cell)]) points.push_back(pointOf(cell));
    std::reverse(points.begin(), points.end());
    return points;
}

} // namespace Vkm::Test

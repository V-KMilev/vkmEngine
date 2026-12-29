#pragma once

// Where a player of Paintball can run, and the way there.

#include <functional>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

namespace Vkm::Engine {
class Scene;
}

namespace Vkm::Test {

/**
 * @brief The yard as a grid of cells, each with the point of its ground where a player has room to stand.
 */
class Ground {
    public:
        /// Feel out the yard in @p scene.
        explicit Ground(Engine::Scene& scene);
        ~Ground() = default;

        Ground(const Ground& other) = default;
        Ground& operator=(const Ground& other) = default;

        Ground(Ground && other) = default;
        Ground& operator=(Ground && other) = default;

    public:
        /// The shortest way from @p from to as near @p to as a player can run, a point for each cell.
        std::vector<glm::vec3> way(const glm::vec3& from, const glm::vec3& to) const;

    private:
        /// Call @p each with every cell that a player can run to from @p cell at once.
        void forNeighbors(int cell, const std::function<void(int)>& each) const;

    private:
        std::vector<std::optional<glm::vec3>> m_points;
};

} // namespace Vkm::Test

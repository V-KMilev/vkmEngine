#include "system/debug_view/mesh_edges.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <tuple>
#include <utility>

#include <glm/gtc/constants.hpp>

#include "vkm_physics/collision/triangle_mesh.h"
#include "vkm_platform/threading/thread_pool.h"

namespace Vkm::Engine {

namespace {

const float LEAST_TURN = glm::radians(20.0f);  ///< Where the surface turns less than this it looks smooth, and has no edge.

struct Side {
    glm::vec3 a;
    glm::vec3 b;
    glm::vec3 normal;  ///< Of the triangle that the side belongs to.
};

struct Edge {
    glm::vec3 a;
    glm::vec3 b;
    float     weight;  ///< Its length times the turn that the surface takes there.
};

auto numbers(const glm::vec3& point) {
    return std::tie(point.x, point.y, point.z);
}

auto ends(const Side& side) {
    return std::tuple_cat(numbers(side.a), numbers(side.b));
}

// Sorted, so that the triangles that meet at an edge have their sides next to each other.
std::vector<Side> sidesOf(const std::vector<glm::vec3>& corners) {
    std::vector<Side> sides;
    sides.reserve(corners.size());
    for (size_t t = 0; t + 2 < corners.size(); t += 3) {
        const glm::vec3 across = glm::cross(corners[t + 1] - corners[t], corners[t + 2] - corners[t]);
        const float size = glm::length(across);
        if (size <= 0.0f) continue;
        for (size_t c = 0; c < 3; ++c) {
            glm::vec3 a = corners[t + c];
            glm::vec3 b = corners[t + (c + 1) % 3];
            if (numbers(b) < numbers(a)) std::swap(a, b);
            sides.push_back({a, b, across / size});
        }
    }
    std::sort(sides.begin(), sides.end(), [](const Side& left, const Side& right) { return ends(left) < ends(right); });
    return sides;
}

float angleBetween(const glm::vec3& a, const glm::vec3& b) {
    return std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
}

} // namespace

std::vector<glm::vec3> shapeEdges(const std::vector<glm::vec3>& corners, size_t most) {
    const std::vector<Side> sides = sidesOf(corners);
    std::vector<Edge> found;
    for (size_t first = 0, end = 0; first < sides.size(); first = end) {
        const Side& side = sides[first];
        float turn = 0.0f;
        for (end = first + 1; end < sides.size() && ends(sides[end]) == ends(side); ++end) {
            turn = std::max(turn, angleBetween(side.normal, sides[end].normal));
        }
        // The surface ends at an edge that one triangle has alone.
        if (end == first + 1) turn = glm::pi<float>();
        if (turn >= LEAST_TURN) found.push_back({side.a, side.b, turn * glm::distance(side.a, side.b)});
    }

    if (found.size() > most) {
        const auto heavier = [](const Edge& left, const Edge& right) { return left.weight > right.weight; };
        std::nth_element(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(most), found.end(), heavier);
        found.resize(most);
    }
    std::vector<glm::vec3> ends;
    ends.reserve(found.size() * 2);
    for (const Edge& edge : found) ends.insert(ends.end(), {edge.a, edge.b});
    return ends;
}

struct MeshEdges::Build {
    std::vector<glm::vec3> edges;        ///< Only the worker touches it until `done` is set.
    std::atomic<bool>      done{false};
};

const std::vector<glm::vec3>& MeshEdges::of(const Physics::TriangleMesh& mesh) {
    static const std::vector<glm::vec3> s_none;
    if (mesh.triangleCount() == 0) return s_none;

    Entry& entry = m_entries[mesh.serial()];
    entry.used = true;
    if (!entry.build) {
        // A copy, as the mesh may be gone before the work is done.
        std::vector<glm::vec3> corners(size_t{mesh.triangleCount()} * 3);
        for (uint32_t t = 0; t < mesh.triangleCount(); ++t) mesh.corners(t, &corners[size_t{t} * 3]);
        entry.build = std::make_shared<Build>();
        Platform::addTask([build = entry.build, corners = std::move(corners)] {
            build->edges = shapeEdges(corners, MAX_EDGES);
            build->done.store(true, std::memory_order_release);
        });
    }
    return entry.build->done.load(std::memory_order_acquire) ? entry.build->edges : s_none;
}

void MeshEdges::dropUnused() {
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (it->second.used) (it++)->second.used = false;
        else                 it = m_entries.erase(it);
    }
}

} // namespace Vkm::Engine

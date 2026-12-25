// Which edges of a mesh show its shape.

#include <cmath>
#include <cstddef>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "io/asset/engine_assets.h"
#include "resource/asset/mesh_asset.h"
#include "system/debug_view/mesh_edges.h"

#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr size_t ALL = 1000;

// A flat piece from `a` along `u` and `v`, as two triangles.
void addQuad(std::vector<glm::vec3>& corners, const glm::vec3& a, const glm::vec3& u, const glm::vec3& v) {
    for (const glm::vec3& corner : {a, a + u, a + u + v, a, a + u + v, a + v}) corners.push_back(corner);
}

// Two pieces, 3 long, that meet along +X, the second one raised by `degrees`.
std::vector<glm::vec3> folded(float degrees) {
    std::vector<glm::vec3> corners;
    const float angle = glm::radians(degrees);
    const glm::vec3 along(3.0f, 0.0f, 0.0f);
    addQuad(corners, {0.0f, 0.0f, -1.0f}, along, {0.0f, 0.0f, 1.0f});
    addQuad(corners, glm::vec3(0.0f), along, {0.0f, std::sin(angle), std::cos(angle)});
    return corners;
}

// How long each edge of a mesh is.
std::vector<float> edgeLengths(const std::vector<glm::vec3>& corners, size_t most = ALL) {
    const std::vector<glm::vec3> ends = shapeEdges(corners, most);
    std::vector<float> lengths;
    for (size_t i = 0; i + 1 < ends.size(); i += 2) lengths.push_back(glm::distance(ends[i], ends[i + 1]));
    return lengths;
}

} // namespace

TEST("a cube has its twelve edges, once each, and none across its flat faces") {
    const MeshAsset cube = engineShape(EngineShapes::CUBE);
    std::vector<glm::vec3> corners;
    for (const uint32_t vertex : cube.indices) corners.push_back(cube.vertices[vertex].position);
    // A triangle without an area adds nothing.
    corners.insert(corners.end(), 3, corners[0]);

    CHECK(edgeLengths(corners) == std::vector<float>(12, 1.0f));
}

TEST("a fold shows once it is sharp, a border always, and past the limit the longest and sharpest are given") {
    constexpr size_t BORDERS = 6;
    CHECK(edgeLengths(folded(0.0f)).size() == BORDERS);
    CHECK(edgeLengths(folded(10.0f)).size() == BORDERS);
    CHECK(edgeLengths(folded(90.0f)).size() == BORDERS + 1);

    // The two long borders, the fold between them, and the short sides after those.
    CHECK(edgeLengths(folded(90.0f), 3) == std::vector<float>(3, 3.0f));
    CHECK(shapeEdges({}, ALL).empty());
}

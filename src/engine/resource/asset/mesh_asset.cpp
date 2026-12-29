#include "resource/asset/mesh_asset.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

#include "resource/asset/skeleton_asset.h"

namespace Vkm::Engine {

void MeshAsset::computeAndSetBounds() {
    if (vertices.empty()) {
        bounds = Math::AABB{};
        return;
    }

    bounds = Math::AABB{vertices[0].position, vertices[0].position};
    for (const Vertex& vertex : vertices) {
        bounds.min = glm::min(bounds.min, vertex.position);
        bounds.max = glm::max(bounds.max, vertex.position);
    }
}

void MeshAsset::computeAndSetSkinRadius(const SkeletonAsset& rig) {
    skinRadius = 0.0f;
    // An empty skin means the mesh is not skinned. Any other difference in length is a broken mesh.
    if (skin.empty() || skin.size() != vertices.size()) return;

    // Where the bind pose puts a bone: the translation of its inverted inverseBind.
    std::vector<glm::vec3> origins(rig.inverseBind.size());
    for (size_t bone = 0; bone < origins.size(); ++bone) {
        origins[bone] = glm::vec3(glm::inverse(rig.inverseBind[bone])[3]);
    }

    for (size_t v = 0; v < skin.size(); ++v) {
        const glm::vec3& position = vertices[v].position;
        for (int k = 0; k < 4; ++k) {
            // A weight on the root that only fills in for a missing one counts too, as it moves the vertex like any other.
            if (skin[v].weights[k] == 0) continue;
            const uint16_t bone = skin[v].bones[k];
            if (bone >= origins.size()) continue;
            skinRadius = std::max(skinRadius, glm::distance(position, origins[bone]));
        }
    }
}

std::string findMeshFault(const MeshAsset& mesh) {
    const size_t vertices = mesh.vertices.size();
    if (mesh.indices.size() % 3 != 0) {
        return std::to_string(mesh.indices.size()) + " indices are not whole triangles";
    }
    // The vertex shader reads every array with one index, so it would read past the end of a shorter one.
    if ((!mesh.skin.empty() && mesh.skin.size() != vertices)
        || (!mesh.lightmapUVs.empty() && mesh.lightmapUVs.size() != vertices)) {
        return std::to_string(mesh.skin.size()) + " skin entries and "
            + std::to_string(mesh.lightmapUVs.size()) + " lightmap coordinates are against "
            + std::to_string(vertices) + " vertices";
    }
    for (const uint32_t index : mesh.indices) {
        if (index >= vertices) {
            return "index " + std::to_string(index) + " is past its " + std::to_string(vertices)
                + " vertices";
        }
    }
    // The vertex shader does not correct the sum of the weights.
    for (const SkinVertex& skin : mesh.skin) {
        const int sum = skin.weights[0] + skin.weights[1] + skin.weights[2] + skin.weights[3];
        if (sum != 255) return "a vertex's skin weights sum to " + std::to_string(sum) + ", not 255";
    }
    // A radius that is no length would make the box of the skin wrong.
    if (!std::isfinite(mesh.skinRadius) || mesh.skinRadius < 0.0f) {
        return "its skin radius " + std::to_string(mesh.skinRadius) + " is not a length";
    }
    // Infinity is a distance here, and NaN is not.
    if (!(mesh.drawnFrom >= 0.0f)) {
        return "the distance it is drawn from, " + std::to_string(mesh.drawnFrom) + ", is not a length";
    }
    return {};
}

} // namespace Vkm::Engine

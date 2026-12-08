#include "cook/mesh_gpu_order.h"

#include <vector>

#include <meshoptimizer.h>

namespace Vkm::Engine {

void optimizeMeshForGpu(MeshAsset& mesh) {
    if (mesh.indices.empty() || mesh.vertices.empty() || !findMeshFault(mesh).empty()) return;

    const size_t indexCount  = mesh.indices.size();
    const size_t vertexCount = mesh.vertices.size();

    meshopt_optimizeVertexCache(mesh.indices.data(), mesh.indices.data(), indexCount, vertexCount);

    std::vector<unsigned int> remap(vertexCount);
    const size_t used = meshopt_optimizeVertexFetchRemap(
        remap.data(),
        mesh.indices.data(),
        indexCount,
        vertexCount
    );
    meshopt_remapIndexBuffer(mesh.indices.data(), mesh.indices.data(), indexCount, remap.data());
    meshopt_remapVertexBuffer(
        mesh.vertices.data(),
        mesh.vertices.data(),
        vertexCount,
        sizeof(Vertex),
        remap.data()
    );
    mesh.vertices.resize(used);
    if (!mesh.skin.empty()) {
        meshopt_remapVertexBuffer(
            mesh.skin.data(),
            mesh.skin.data(),
            vertexCount,
            sizeof(SkinVertex),
            remap.data()
        );
        mesh.skin.resize(used);
    }
    if (!mesh.lightmapUVs.empty()) {
        meshopt_remapVertexBuffer(
            mesh.lightmapUVs.data(),
            mesh.lightmapUVs.data(),
            vertexCount,
            sizeof(glm::vec2),
            remap.data()
        );
        mesh.lightmapUVs.resize(used);
    }
}

} // namespace Vkm::Engine

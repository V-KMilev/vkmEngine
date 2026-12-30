#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "base/math/aabb.h"

#include "resource/resource.h"
#include "resource/handle.h"

namespace Vkm::Engine {

struct SkeletonAsset;

/**
 * @brief One vertex, in model space.
 *
 * The tangent points the way U grows, and cross(normal, tangent) * w points the way V grows.
 */
struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec4 tangent;   ///< w is the handedness, +1 or -1.
};

/**
 * @brief Which bones move one vertex, and how much.
 *
 * MeshAsset::skin has one for each vertex.
 */
struct SkinVertex {
    uint16_t bones[4];    ///< Indices into the bones of the skeleton that MeshAsset::skeleton names.
    uint8_t  weights[4];  ///< The share of each bone, out of 255. They sum to exactly 255.
};

/**
 * @brief A mesh on the CPU: vertices, the triangles that index them, and a bounding box.
 */
struct MeshAsset : public Resource {
    static inline const float REFERENCE_P11    = glm::root_three<float>();  ///< projection[1][1], 1 / tan(30 degrees), for the vertical field of view of 60 degrees that `drawnFrom` is meant for.
    static constexpr float    REFERENCE_HEIGHT = 1080.0f;                   ///< The height in pixels of the image that `drawnFrom` is meant for.

    static constexpr uint32_t LIGHTMAP_PACK_TEXELS  = 256;  ///< The side that the pack of the charts of lightmapUVs aims for, in texels. A mesh with many charts takes a larger one (lightmapSide).
    static constexpr uint32_t LIGHTMAP_PACK_PADDING = 4;    ///< The texels kept empty between charts in a lightmap of the side that they were packed for.

    std::vector<Vertex>   vertices = {};
    std::vector<uint32_t> indices  = {};

    std::vector<SkinVertex> skin = {};  ///< The bones of each vertex. It is empty, or as long as `vertices`, and the mesh is skinned exactly when it is not empty.

    std::vector<glm::vec2> lightmapUVs = {};  ///< A second set of texture coordinates, which a baked lightmap is read with. It is empty, or has one for each vertex.

    uint32_t lightmapSide = 0;  ///< The side, in texels, of the lightmap that the charts of `lightmapUVs` were packed for, LIGHTMAP_PACK_PADDING texels apart. 0 without them.

    std::string chartsOf = "";  ///< The name of the mesh that `lightmapUVs` were made for, which can be a finer level of this one; empty without them. Two meshes with the same name here can use one lightmap.

    std::string skeleton = "";  ///< The name of the rig that `skin` refers to; empty for a mesh that is not skinned. It serves only to compare.

    std::string material = "";  ///< The name of the material that the model file gave this mesh; empty when there is none. An entity draws with the material its Mesh component names.

    float skinRadius = 0.0f;  ///< The largest distance from a vertex to a bone that moves it; 0 for a mesh that is not skinned. A box around the bones, grown by it, holds the whole skin.

    Math::AABB bounds;  ///< In model space (computeAndSetBounds).

    std::vector<Handle<MeshAsset>> levels = {};  ///< Its coarser copies, near to far, each drawn from its own `drawnFrom` on. The load of a model's mesh fills them in, and no file holds them.

    float drawnFrom = std::numeric_limits<float>::infinity();  ///< For a mesh in the `levels` of another one: how far away it is drawn in its place, in meters, on an object of scale 1. Infinity for never, as for a copy that is hardly coarser.

    bool loading = false;  ///< True while a worker reads the mesh.

    /// How far away one pixel of the image that `drawnFrom` is meant for spans @p size meters: where a level whose error is that size starts.
    static float distanceSpanning(float size) { return size * (REFERENCE_HEIGHT * REFERENCE_P11 * 0.5f); }

    /**
     * @brief Set bounds to the box around every vertex.
     *
     * A mesh without vertices gets an empty box at the origin.
     */
    void computeAndSetBounds();

    /**
     * @brief Set skinRadius.
     *
     * Call it after filling a skinned mesh, as a radius left at zero gives a box that does not hold the skin.
     *
     * @param rig The rig that `skin` refers to. The bones are measured where its bind pose puts them.
     */
    void computeAndSetSkinRadius(const SkeletonAsset& rig);
};

/**
 * @brief Find why a mesh cannot be drawn.
 *
 * It checks what the vertex shader and the mesh tools read without checking.
 *
 * @param mesh The mesh to check.
 * @return The first fault found, worded to follow "cannot be drawn - ", or an empty string when there is none.
 */
std::string findMeshFault(const MeshAsset& mesh);

using MeshHandle = Handle<MeshAsset>;

} // namespace Vkm::Engine

#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/component/physics/collider.h"

namespace Vkm::Engine {

class ResourceManager;
struct MeshAsset;

inline constexpr int COLLIDER_FIT_MAX_DETAIL = 64;  ///< The highest `detail` of fitBoxesToMesh(). The boxes can grow in number with its square.

/**
 * @brief Fill a mesh's solid volume with boxes: one for each stretch that a ray along X is inside, in a grid of cells in Y and Z.
 *
 * Cells side by side with the same stretch share one box, so a mesh that is a box gets one at any detail.
 *
 * @param mesh   The mesh.
 * @param detail How many cells the grid has along each axis, clamped to 1 to COLLIDER_FIT_MAX_DETAIL. 1 gives the bounding box.
 * @param scale  The scale of the entity's Transform, worked into the boxes.
 * @return At least one box, the bounding box when no ray finds an inside. A flat mesh gets its thickness behind its faces.
 */
std::vector<ColliderPart> fitBoxesToMesh(const MeshAsset& mesh, int detail, const glm::vec3& scale);

/**
 * @brief Change the size of @p parts for a Transform whose scale changed from @p from to @p to.
 *
 * A mirrored entity gets mirrored parts. A capsule's height changes with Y, and its radius with the geometric mean of X and Z. A terrain part does not change.
 *
 * @param parts The parts, made for @p from.
 * @param from  The scale that they were made for. An axis of 0 leaves the sizes along it as they are.
 * @param to    The new scale.
 * @return The parts. No size is below Physics::MIN_SIZE, and no mesh scale below MIN_MESH_SCALE.
 */
std::vector<ColliderPart> rescaleParts(
    std::vector<ColliderPart> parts,
    const glm::vec3& from,
    const glm::vec3& to
);

/**
 * @brief Add a part to @p collider that is made of the triangles of @p mesh, for static geometry.
 *
 * Triangles have no inside, so a body that is deep in them is not pushed out, and two mesh parts never collide.
 *
 * @param resources Holds @p mesh.
 * @param collider  Keeps its other parts.
 * @param mesh      The mesh.
 * @param scale     The scale for every vertex. The physics ignores the Transform's.
 * @return How many triangles the part has. With 0 no part was added.
 */
uint32_t addMeshCollider(
    const ResourceManager& resources,
    Collider& collider,
    MeshHandle mesh,
    const glm::vec3& scale = glm::vec3(1.0f)
);

} // namespace Vkm::Engine

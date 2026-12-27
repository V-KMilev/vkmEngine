#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_physics/geometry/bounds.h"
#include "vkm_physics/part.h"

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "ecs/entity.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;

inline constexpr float MIN_MESH_SCALE = 1e-3f;  ///< The smallest scale of a mesh part on any axis, so that dragging a scale through zero never flattens the triangles.

/**
 * @brief The shape of a collider part, which decides the fields that the physics reads.
 */
enum class ColliderShape : uint8_t {
    Box     = 0,   ///< Uses center and halfExtents.
    Capsule = 1,   ///< Along local +Y. Uses center, radius and halfHeight.
    Mesh    = 2,   ///< The triangles of a mesh. Uses center, mesh and meshScale.
    Terrain = 3,   ///< The ground of the entity's Terrain. Uses no field.
    Count
};

/**
 * @brief One shape of a collider, in the entity's local frame but for its scale, which the physics ignores.
 */
struct ColliderPart {
    ColliderShape       shape       = ColliderShape::Box;
    glm::vec3           center      = {0.0f, 0.0f, 0.0f};
    glm::vec3           halfExtents = {0.5f, 0.5f, 0.5f};
    float               radius      = 0.5f;
    float               halfHeight  = 0.5f;
    AssetRef<MeshAsset> mesh        = {};
    glm::vec3           meshScale   = {1.0f, 1.0f, 1.0f};
};

/**
 * @brief The shape that an entity collides as, made of one part or more in the frame of its Transform.
 */
struct Collider {
    std::vector<ColliderPart> parts = { ColliderPart{} };

    bool isTrigger = false;
    bool enabled   = true;
};

/**
 * @brief A collider part in the form that the physics reads.
 *
 * @param scene  Holds the collider and its CollisionMeshes.
 * @param entity The collider's entity. A terrain part uses its Terrain.
 * @param part   One part of its Collider.
 * @return The part. It touches nothing while its mesh or terrain has nothing built yet.
 */
Physics::Part physicsPartOf(const Scene& scene, EntityId entity, const ColliderPart& part);

/**
 * @brief Whether no triangles of a part are being built.
 *
 * After a change of its mesh, those built last are used until then.
 *
 * @param scene Holds the collider and its CollisionMeshes.
 * @param part  One part of its Collider.
 * @return False from the request until the build is collected (buildColliderTriangles).
 */
bool colliderPartBuilt(const Scene& scene, const ColliderPart& part);

/**
 * @brief Bring the triangles and the ground of a scene's colliders up to date.
 *
 * Triangles are built off the frame, and the ground of a terrain here.
 *
 * @param scene     The scene that holds the colliders and their CollisionMeshes.
 * @param resources The manager that holds their meshes and terrains.
 */
void buildColliderTriangles(Scene& scene, const ResourceManager& resources);

/**
 * @brief The box around all parts of a collider, in the body's own frame.
 *
 * @param scene    The scene that holds the collider's triangles and ground.
 * @param entity   The collider's entity.
 * @param collider The collider.
 * @return The box, or a point at the origin when there are no parts.
 */
Physics::AABB colliderLocalBounds(const Scene& scene, EntityId entity, const Collider& collider);

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::ColliderShape, "Box", "Capsule", "Mesh", "Terrain")

// Every shape's fields are reflected, so changing the shape and back keeps the values.
VKM_REFLECT_BEGIN(::Vkm::Engine::ColliderPart)
    VKM_F(shape, "Which of its fields it reads: a box's, a capsule's or a mesh's. A sphere is a capsule whose half height is 0.")
    VKM_F(center, "Offset from the entity's origin")
    VKM_F(halfExtents, Physics::MIN_SIZE, Physics::MAX_EXTENT, "A box's half sizes")
    VKM_F(radius, Physics::MIN_SIZE, Physics::MAX_EXTENT, "A capsule's radius")
    VKM_F(halfHeight, 0.0f, Physics::MAX_EXTENT, "Half a capsule's segment, caps excluded: 0 is a sphere")
    VKM_F(mesh, "The mesh whose triangles it is")
    VKM_F(meshScale, MIN_MESH_SCALE, 1000.0f, "Scales every vertex, as the Transform's scale does not")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::Collider)
    VKM_F(isTrigger, "Reports overlaps as events and is never pushed")
    VKM_F(enabled, "Off: inert, with no contacts and no debug drawing; for pooled objects")
    VKM_F(parts, "One or more parts in the entity's frame; a unit box by default")
VKM_REFLECT_END()

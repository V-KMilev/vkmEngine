#pragma once

#include <optional>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/ray.h"
#include "ecs/entity.h"
#include "resource/asset/mesh_asset.h"
#include "view/mesh_pick.h"

namespace Vkm::Engine {

class Scene;
class ResourceManager;

/// Where the editor's view looks.
struct ViewAim {
    Math::Ray ray;                               ///< From the viewpoint straight ahead.
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};  ///< Of the view in the world.
    float     focus = 0.0f;                      ///< EditorViewpoint::focus.
    bool      known = false;                     ///< Whether a frame has set the values yet.
};

/// Finds where a new entity goes, and how far an entity must drop to rest on something.
namespace ViewPlacement {

/// Where a ray has met a surface.
struct SurfaceHit {
    float     t = 0.0f;      ///< The distance along the ray.
    glm::vec3 normal{0.0f};  ///< Of the surface, of unit length, toward the ray's origin.
    EntityId  entity = {};   ///< The entity with the mesh or the terrain.
};

/**
 * @brief Find the first mesh or terrain that @p ray meets, at any distance.
 *
 * Nothing hidden is met, and a mesh with a skin is met at its box.
 *
 * @param scene     The scene to test.
 * @param resources Where their assets are found.
 * @param ray       In world space.
 * @param ignore    Entities to skip.
 * @param faces     Which sides of a mesh count.
 * @return None when the ray meets nothing.
 */
std::optional<SurfaceHit> firstSurface(
    const Scene& scene,
    const ResourceManager& resources,
    const Math::Ray& ray,
    const std::vector<EntityId>& ignore = {},
    Faces faces = Faces::Both
);

/**
 * @brief How far @p entity, with everything under it, must move down to rest on what is below it.
 *
 * A ray goes straight down through the center of their boxes, from the top, to the first surface that is not their own, nor the underside of what stands on them, or to the ground plane.
 *
 * @param scene     Holds the entity.
 * @param resources Where the assets are found.
 * @param entity    It must have a Transform.
 * @return In world units. Negative when it must move up, out of what it is sunk into. None when nothing is below it.
 */
std::optional<float> dropBelow(const Scene& scene, const ResourceManager& resources, EntityId entity);

/**
 * @brief How far @p mesh reaches below its origin.
 *
 * @param resources Where the mesh is found.
 * @param mesh      It can be null or no longer exist.
 * @return In the mesh's own units. 0 when there is no mesh.
 */
float meshBase(const ResourceManager& resources, MeshHandle mesh);

/**
 * @brief Move a new entity to where @p aim looks.
 *
 * It goes where the ray meets a surface or, within EditorViewpoint::FRAMED_FARTHEST focus distances, the ground plane. Otherwise it goes straight ahead at the distance of the focus. It goes to the origin until a frame has set @p aim.
 *
 * At a surface that is steeper than 45 degrees, and at one that is seen from below, the entity moves out until its boxes and the bulb of its lamp are in front of it. It then stands on what is below it, if that is less than its own height away.
 *
 * @param scene     Holds the entity, which must have a Transform and no parent.
 * @param resources Where the assets are found. A mesh that is still loading has no box.
 * @param entity    The new entity.
 * @param aim       Where the editor's view looks, or the ray under the cursor.
 * @param base      How far above the surface the entity's origin goes, in world units.
 * @return True when it is at a surface or on the ground plane.
 */
bool place(Scene& scene, const ResourceManager& resources, EntityId entity, const ViewAim& aim, float base);

} // namespace ViewPlacement

} // namespace Vkm::Engine

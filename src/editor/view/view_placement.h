#pragma once

#include <optional>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/ray.h"
#include "ecs/entity.h"
#include "resource/asset/mesh_asset.h"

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
    float    t = 0.0f;  ///< The distance along the ray.
    EntityId entity;    ///< The entity with the mesh or the terrain.
};

/**
 * @brief Find the first mesh or terrain that @p ray meets, at any distance.
 *
 * Both sides of a triangle count. Nothing hidden is met, and a mesh with a skin is met at its box.
 *
 * @param scene     The scene to test.
 * @param resources Where their assets are found.
 * @param ray       In world space.
 * @param ignore    Entities to skip.
 * @return None when the ray meets nothing.
 */
std::optional<SurfaceHit> firstSurface(
    const Scene& scene,
    const ResourceManager& resources,
    const Math::Ray& ray,
    const std::vector<EntityId>& ignore = {}
);

/**
 * @brief How far @p entity, with everything under it, must move down to rest on what is below it.
 *
 * A ray goes straight down through the center of their boxes, from the top, to the first surface that is not their own or to the ground plane.
 *
 * @param scene     Holds the entity.
 * @param resources Where the assets are found.
 * @param entity    It must have a Transform.
 * @return In world units. Negative when it must move up, out of what it is sunk into. None when nothing is below it.
 */
std::optional<float> dropBelow(const Scene& scene, const ResourceManager& resources, EntityId entity);

/**
 * @brief Find where along @p ray a new entity goes, by the same rule as placeInView().
 *
 * @param scene     The scene to test.
 * @param resources Where the assets are found.
 * @param ray       In world space, such as the one under the cursor.
 * @param focus     ViewAim::focus. It is how far along the ray the entity goes when the ray meets nothing.
 * @param base      How far above the surface or the ground plane the entity's origin goes, in world units.
 * @param ignore    Entities that the ray passes through: the new one, when the scene holds it already.
 * @return In world space.
 */
glm::vec3 placeAlong(
    const Scene& scene,
    const ResourceManager& resources,
    const Math::Ray& ray,
    float focus,
    float base,
    const std::vector<EntityId>& ignore = {}
);

/**
 * @brief How far @p mesh reaches below its origin.
 *
 * @param resources Where the mesh is found.
 * @param mesh      It can be null or no longer exist.
 * @return In the mesh's own units. 0 when there is no mesh.
 */
float meshBase(const ResourceManager& resources, MeshHandle mesh);

/**
 * @brief Find where a new entity goes.
 *
 * It is the origin until a frame has set @p aim.
 *
 * The entity goes where the center of the view meets a surface or, within EditorViewpoint::FRAMED_FARTHEST focus distances, the ground plane, and is raised by @p base there. Otherwise it goes straight ahead at the distance of the focus.
 *
 * @param scene     The scene to test.
 * @param resources Where the assets are found.
 * @param aim       Where the editor's view looks.
 * @param base      How far above the surface or the ground plane the entity's origin goes, in world units.
 * @param ignore    As for placeAlong().
 * @return In world space.
 */
glm::vec3 placeInView(
    const Scene& scene,
    const ResourceManager& resources,
    const ViewAim& aim,
    float base,
    const std::vector<EntityId>& ignore = {}
);

} // namespace ViewPlacement

} // namespace Vkm::Engine

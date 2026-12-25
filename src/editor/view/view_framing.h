#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

struct FrameContext;
class CameraControllerSystem;
class ResourceManager;
class Scene;

/**
 * @brief Functions that move the editor's view to something in the scene, and the boxes they need.
 *
 * Nothing moves while the camera controller does not fly (CameraControllerSystem::setStance).
 */
namespace ViewFraming {

/**
 * @brief The distance at which a thing fits into the view.
 *
 * @param radius      Of the sphere around it, in world units.
 * @param fieldOfView Of the view, in radians.
 * @return In world units.
 */
float fitDistance(float radius, float fieldOfView);

/**
 * @brief Move the view so that @p selection, with everything under it, is fully visible.
 *
 * An entity is framed by the box that the frame drew it with, which follows its pose, or else by worldBox(). Nothing happens when no entity has a Transform.
 *
 * @param ctx Gives the scene and the frame's boxes.
 * @param selection Entities that no longer exist are skipped.
 * @param camera The view to move.
 */
void frameSelected(
    const FrameContext& ctx,
    const std::vector<EntityId>& selection,
    CameraControllerSystem& camera
);

/**
 * @brief Put the view where @p entity is, looking along its forward direction.
 *
 * A roll of the entity is ignored.
 *
 * @param scene  Holds the entity.
 * @param entity Nothing happens when it has no Transform.
 * @param camera The view to move.
 */
void viewFromEntity(const Scene& scene, EntityId entity, CameraControllerSystem& camera);

/**
 * @brief The box of one entity in the world: that of its terrain or its mesh, or else its position.
 *
 * A mesh with a skin has the box of its bind pose.
 *
 * @param scene     Holds the entity, which must have a Transform.
 * @param resources Where the entity's assets are found.
 * @param id        The entity.
 * @return In world space. A single point for an entity without a mesh or a terrain.
 */
Math::AABB worldBox(const Scene& scene, const ResourceManager& resources, EntityId id);

/**
 * @brief The box of @p entity and of everything under it (worldBox).
 *
 * @param scene     Holds the entity.
 * @param resources Where the entities' assets are found.
 * @param entity    Only what has a Transform counts.
 * @return In world space. Empty when nothing counts.
 */
Math::AABB subtreeBox(const Scene& scene, const ResourceManager& resources, EntityId entity);

/**
 * @brief Move the view so that everything the frame draws fits in it.
 *
 * Objects outside the view count too, as this is the way back to them. Nothing happens when nothing is drawn.
 *
 * @param ctx Gives the frame's render objects.
 * @param camera The view to move.
 */
void frameAll(const FrameContext& ctx, CameraControllerSystem& camera);

/**
 * @brief How far from @p target the view must be, so that everything the frame draws is in front of it.
 *
 * Objects outside the view count too, because an orthographic view cuts off what is behind its near plane.
 *
 * @param ctx    Gives the frame's render objects.
 * @param target The point that the view will look at.
 * @return In world units, to the farthest corner of a box. 0 when nothing is drawn.
 */
float clearance(const FrameContext& ctx, const glm::vec3& target);

} // namespace ViewFraming

} // namespace Vkm::Engine

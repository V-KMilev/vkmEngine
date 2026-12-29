#pragma once

#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_physics/part.h"
#include "vkm_physics/sweep.h"

#include "base/math/aabb.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct Collider;
struct Rigidbody;

/**
 * @brief What a query hit.
 *
 * A ray that starts inside a body hits it at distance 0.
 */
struct RayHit {
    EntityId  entity   = {};
    float     distance = 0.0f;                ///< From the start of the ray, in meters.
    glm::vec3 point    = {0.0f, 0.0f, 0.0f};  ///< In world space.
    glm::vec3 normal   = {0.0f, 1.0f, 0.0f};  ///< Points out of the surface, toward the caster.
};

/**
 * @brief Says which bodies a query can hit.
 */
struct QueryFilter {
    EntityId ignore      = {};     ///< This entity and the bones of its Ragdoll are never hit.
    bool     hitTriggers = false;
    bool     hitStatic   = true;   ///< Static and Kinematic bodies.
    bool     hitDynamic  = true;   ///< Dynamic bodies, and bones that the animation poses.

    int layerMask = ~0;  ///< The layers that can be hit, one bit each.

    int casterLayer = 0;  ///< The layer of the body that the query stands for. A body is then hit only if its collidesWith includes it. 0 checks nothing.

    /**
     * @brief Whether a query with this filter can hit a body with @p body and @p collider.
     *
     * It checks neither `ignore` nor whether a water's ice is there (collidesNow).
     */
    bool sees(const Rigidbody& body, const Collider& collider) const;
};

/**
 * @brief Cast a ray through the scene and return the nearest body it hits.
 *
 * It finds entities with a Rigidbody and a Collider that collides now (collidesNow).
 *
 * Each call looks at every body. For many rays at one moment, use QueryParts.
 *
 * @param scene       The scene to search.
 * @param origin      The start of the ray, in world space.
 * @param direction   Of any length but zero.
 * @param maxDistance In meters. With 0 or less nothing is hit.
 * @param filter      Which bodies can be hit.
 * @return The nearest hit, or no value. Of two at the same distance, the lower entity slot wins.
 */
std::optional<RayHit> raycast(
    Scene& scene,
    const glm::vec3& origin,
    const glm::vec3& direction,
    float maxDistance,
    const QueryFilter& filter = {}
);

/**
 * @brief Move a sphere through the scene and stop it at the first body it meets.
 *
 * It finds the same bodies as raycast().
 *
 * The sphere's center is then at `origin + normalize(direction) * distance`.
 *
 * @param scene       The scene to search.
 * @param origin      The sphere's center at the start, in world space.
 * @param radius      In meters. With 0 or less this is raycast().
 * @param direction   Of any length but zero.
 * @param maxDistance How far the center may move, in meters.
 * @param filter      Which bodies can be hit.
 * @return As from raycast().
 */
std::optional<RayHit> spherecast(
    Scene& scene,
    const glm::vec3& origin,
    float radius,
    const glm::vec3& direction,
    float maxDistance,
    const QueryFilter& filter = {}
);

/**
 * @brief Find every body whose collider touches a sphere.
 *
 * It finds the same bodies as raycast().
 *
 * @param scene  The scene to search.
 * @param center In world space.
 * @param radius In meters. With 0 or less nothing is found.
 * @param found  Replaced by each body once, the lowest entity slot first.
 * @param filter Which bodies can be found.
 */
void overlapSphere(
    Scene& scene,
    const glm::vec3& center,
    float radius,
    std::vector<EntityId>& found,
    const QueryFilter& filter = {}
);

/**
 * @brief The collider parts that a QueryFilter allows, collected once for many rays.
 *
 * A ray hits a body where it was at gather(). Gather in the tick or the frame that casts, because buildColliderTriangles() can replace the meshes it points into before the next.
 */
class QueryParts {
    public:
        QueryParts() = default;
        ~QueryParts() = default;

        QueryParts(const QueryParts& other) = default;
        QueryParts& operator=(const QueryParts& other) = default;

        QueryParts(QueryParts && other) noexcept = default;
        QueryParts& operator=(QueryParts && other) noexcept = default;

        /**
         * @brief Collect every part that @p filter allows and whose box in the world touches @p around.
         *
         * @param scene  The scene to search.
         * @param filter Which bodies can be hit.
         * @param around The box that the rays stay in, in world space.
         */
        void gather(Scene& scene, const QueryFilter& filter, const Math::AABB& around);

        /**
         * @brief Cast a ray against the collected parts, as raycast() does against the scene.
         *
         * @param origin      The start of the ray, in world space.
         * @param direction   Of any length but zero.
         * @param maxDistance In meters. With 0 or less nothing is hit.
         * @param ignore      A body that the ray passes through. May be null.
         * @return As from the other raycast().
         */
        std::optional<RayHit> raycast(
            const glm::vec3& origin,
            const glm::vec3& direction,
            float maxDistance,
            EntityId ignore = {}
        ) const;

        bool empty() const { return m_parts.empty(); }

    private:
        struct Placed {
            EntityId      entity;
            Physics::Part part;
            Physics::Pose pose;        ///< The pose of its body.
            glm::vec3     mid{0.0f};   ///< The center of the part's box in the world.
            glm::vec3     half{0.0f};  ///< Half the size of that box, with the contact tolerance added.
        };

    private:
        std::vector<Placed> m_parts;
};

} // namespace Vkm::Engine

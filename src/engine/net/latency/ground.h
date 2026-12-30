#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/rotation.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

/**
 * @brief The place and the turn in the world of ground that carries a character, at a moment that is not the present.
 *
 * Its scale is left out, as physics carries by the place and the turn alone. Another character carries by its place alone, as it turns without who stands on it.
 *
 * @tparam PoseAt Takes an EntityId and the Transform that it has now, and writes the position and the rotation that it had at that moment.
 * @param scene  The world with it.
 * @param ground The entity that is stood on. Null gives the identity.
 * @param poseAt Called for the ground and for each entity above it.
 * @return The pose as a matrix, without scale.
 */
template<typename PoseAt>
glm::mat4 groundPose(const Scene& scene, EntityId ground, PoseAt&& poseAt) {
    Transform own;
    glm::mat4 parentWorld(1.0f);
    HierarchyOperations::forSelfAndAncestors(scene, ground, [&](EntityId part) {
        const Transform* now = scene.tryGet<Transform>(part);
        Transform at = now ? *now : Transform{};
        poseAt(part, at);
        if (part == ground) own = at;
        else                parentWorld = Transform::computeModelMatrix(at) * parentWorld;
        return true;
    });
    const bool turns = !scene.has<CharacterController>(ground);
    glm::mat4 pose   = turns ? glm::mat4_cast(Math::worldRotationUnder(parentWorld, own.rotation)) : glm::mat4(1.0f);
    pose[3] = parentWorld * glm::vec4(own.position, 1.0f);
    return pose;
}

/**
 * @brief How ground carries what stands on it from one of its poses to another.
 *
 * @return A matrix that takes a place in the world. Exactly the identity for two equal poses, as an inverse would round the place on ground that stands still.
 */
inline glm::dmat4 carriedAlong(const glm::mat4& from, const glm::mat4& to) {
    return from == to ? glm::dmat4(1.0) : glm::dmat4(to) * glm::inverse(glm::dmat4(from));
}

} // namespace Vkm::Engine

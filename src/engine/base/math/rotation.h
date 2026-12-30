#pragma once

#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/axes.h"

namespace Vkm::Engine::Math {

/**
 * @brief The direction that an orientation faces, which is -Z without a rotation.
 *
 * @param rotation The orientation.
 * @return The forward direction, with length 1.
 */
inline glm::vec3 computeForward(const glm::quat& rotation) {
    return glm::normalize(rotation * WORLD_FORWARD);
}

/**
 * @brief The up direction of an orientation.
 *
 * @param rotation The orientation.
 * @return The up direction, with length 1.
 */
inline glm::vec3 computeUp(const glm::quat& rotation) {
    return glm::normalize(rotation * WORLD_UP);
}

/**
 * @brief The right direction of an orientation, which is +X without a rotation.
 *
 * @param rotation The orientation.
 * @return The right direction, with length 1.
 */
inline glm::vec3 computeRight(const glm::quat& rotation) {
    return glm::normalize(rotation * WORLD_RIGHT);
}

/**
 * @brief The rotation in a model matrix, whatever its scale.
 *
 * A mirror is taken to be on the X axis, as in Transform::fromModelMatrix(), and an axis scaled to zero never gives NaN.
 *
 * @param worldMatrix The model matrix. Its translation is ignored.
 * @return The rotation, normalized.
 */
inline glm::quat worldRotationOf(const glm::mat4& worldMatrix) {
    glm::mat3 basis(worldMatrix);
    const bool mirrored = glm::determinant(basis) < 0.0f;

    for (int axis = 0; axis < 3; ++axis) {
        const float length = glm::length(basis[axis]);
        basis[axis] = length != 0.0f ? basis[axis] / length : glm::vec3(0.0f);
    }
    // Without this, quat_cast would take the mirror for a rotation.
    if (mirrored) basis[0] = -basis[0];

    for (int axis = 0; axis < 3; ++axis) {
        if (glm::dot(basis[axis], basis[axis]) > 0.0f) continue;

        const glm::vec3 implied = glm::cross(basis[(axis + 1) % 3], basis[(axis + 2) % 3]);
        basis[axis] = glm::dot(implied, implied) > 0.0f ? implied : glm::mat3(1.0f)[axis];
    }

    return glm::normalize(glm::quat_cast(basis));
}

/// @p rotation as a mirroring parent shows it, and back again: the mirror is on the X axis, as in worldRotationOf().
inline glm::quat mirroredBy(const glm::mat4& parentWorld, const glm::quat& rotation) {
    if (glm::determinant(glm::mat3(parentWorld)) >= 0.0f) return rotation;
    return glm::quat(rotation.w, rotation.x, -rotation.y, -rotation.z);
}

/**
 * @brief The rotation in the world of what is turned by @p local under a parent: the parent's, and then its own, with the scale of neither.
 *
 * The rotation in the product of their matrices is another under a parent stretched on one axis, and a body that spins would not turn evenly in it.
 *
 * @param parentWorld The parent's model matrix; identity with no parent.
 * @param local       The rotation in the parent's space.
 * @return The rotation, normalized.
 */
inline glm::quat worldRotationUnder(const glm::mat4& parentWorld, const glm::quat& local) {
    return glm::normalize(worldRotationOf(parentWorld) * mirroredBy(parentWorld, local));
}

/**
 * @brief The rotation that faces @p direction, held upright by @p up.
 *
 * @param direction Of any length except zero, and not parallel to @p up.
 * @param up        The direction that counts as up.
 * @return The orientation.
 */
inline glm::quat lookRotation(const glm::vec3& direction, const glm::vec3& up = {0.0f, 1.0f, 0.0f}) {
    return glm::quatLookAt(glm::normalize(direction), up);
}

/**
 * @brief The rotation made of a yaw about world up and a pitch about the right axis after that turn.
 *
 * @param yaw   Radians. Larger turns to the left.
 * @param pitch Radians above the horizon, not clamped here.
 * @return The rotation.
 */
inline glm::quat fromYawPitch(float yaw, float pitch) {
    return glm::angleAxis(yaw, WORLD_UP) * glm::angleAxis(pitch, WORLD_RIGHT);
}

/**
 * @brief Two directions at a right angle to @p dir and to each other.
 *
 * @param dir       A unit vector.
 * @param[out] outT The first one, with length 1.
 * @param[out] outB The second one, cross(outT, dir), with length 1.
 */
inline void orthoBasis(const glm::vec3& dir, glm::vec3& outT, glm::vec3& outB) {
    outT = glm::normalize(glm::cross(dir, stableUp(dir)));
    outB = glm::normalize(glm::cross(outT, dir));
}

/**
 * @brief The yaw and pitch with which fromYawPitch() faces a direction.
 *
 * @param direction  Of any length except zero.
 * @param[out] yaw   Radians about world up.
 * @param[out] pitch Radians above the horizon.
 */
inline void toYawPitch(const glm::vec3& direction, float& yaw, float& pitch) {
    const glm::vec3 d = glm::normalize(direction);
    pitch = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z));
    // Both are negated because yaw 0 is -Z.
    yaw = std::atan2(-d.x, -d.z);
}

} // namespace Vkm::Engine::Math

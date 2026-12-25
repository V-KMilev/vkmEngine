#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "base/math/rotation.h"
#include "base/reflect/reflect.h"
#include "resource/asset/bone_pose.h"

namespace Vkm::Engine {

/**
 * @brief Where an entity is, how it is turned and how large it is, relative to its parent, or to the world when it has none.
 */
struct Transform {
    glm::vec3 position = {0.0f, 0.0f, 0.0f};
    glm::quat rotation = {1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale    = {1.0f, 1.0f, 1.0f};

    /**
     * @brief Make a Transform from a bone's pose.
     *
     * @param pose The bone's local position, rotation and scale.
     * @return The same values as a Transform.
     */
    static Transform fromPose(const BonePose& pose) { return {pose.position, pose.rotation, pose.scale}; }

    /// These values as a bone's pose.
    BonePose pose() const { return {position, rotation, scale}; }

    /**
     * @brief The model matrix of a Transform.
     *
     * @param transform The Transform.
     * @return translation * rotation * scale.
     */
    static glm::mat4 computeModelMatrix(const Transform& transform) {
        const glm::mat4 rot = glm::mat4_cast(transform.rotation);

        glm::mat4 model;
        model[0] = rot[0] * transform.scale.x;
        model[1] = rot[1] * transform.scale.y;
        model[2] = rot[2] * transform.scale.z;
        model[3] = glm::vec4(transform.position, 1.0f);

        return model;
    }

    /**
     * @brief The Transform from which computeModelMatrix() makes a matrix.
     *
     * Shear is lost.
     *
     * @param model The matrix to take apart.
     * @return The position, rotation and scale in it.
     */
    static Transform fromModelMatrix(const glm::mat4& model) {
        const glm::mat3 basis(model);

        Transform out;
        out.position = glm::vec3(model[3]);
        out.scale    = {glm::length(basis[0]), glm::length(basis[1]), glm::length(basis[2])};

        // No rotation can mirror, so a mirror becomes a negative scale on X, the axis from which Math::worldRotationOf() removes it.
        if (glm::determinant(basis) < 0.0f) out.scale.x = -out.scale.x;

        out.rotation = Math::worldRotationOf(model);

        return out;
    }

    /**
     * @brief The view matrix of a camera with this Transform.
     *
     * @param transform The camera's pose, which looks along -Z.
     * @return The matrix from world space to view space.
     */
    static glm::mat4 computeView(const Transform& transform) {
        return glm::lookAt(
            transform.position,
            transform.position + Math::computeForward(transform.rotation),
            Math::computeUp(transform.rotation)
        );
    }
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Transform)
    VKM_F(position)
    VKM_F(rotation)
    VKM_F(scale)
VKM_REFLECT_END()

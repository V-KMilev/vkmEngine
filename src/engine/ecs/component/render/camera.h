#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/// How a camera projects the world.
enum class ProjectionType {
    Perspective  = 0,
    Orthographic = 1,
    Count
};

/**
 * @brief A camera: how it projects, and whether the game may look through it.
 *
 * The entity's Transform places it.
 */
struct Camera {
    static constexpr float VIEWMODEL_Z_NEAR = 0.01f;      ///< The near plane of viewmodel meshes, closer than the world's so that a weapon held close is not cut off.
    static constexpr float MAX_FAR          = 100000.0f;  ///< The farthest far plane that the inspector offers, in meters. Captures draw this far too.
    static constexpr float MIN_FOV_Y        = 0.1745f;    ///< The narrowest vertical field of view a camera takes, 10 degrees.
    static constexpr float MAX_FOV_Y        = 2.967f;     ///< The widest, 170 degrees.

    ProjectionType projection     = ProjectionType::Perspective;
    float          fovY           = glm::radians(70.0f);
    bool           takesPlayerFov = false;
    float          orthoHeight    = 10.0f;
    float          aspect         = 0.0f;
    float          zNear          = 0.1f;
    float          zFar           = 1000.0f;
    bool           active         = true;

    float viewmodelFovY = 0.0f;

    float zoom = 1.0f;  ///< Its share of the field of view, such as 0.75 while aiming. A FollowCamera turns slower alike. Not saved.

    /**
     * @brief The vertical field of view @p camera draws at.
     *
     * @param camera    The camera.
     * @param playerFov The player's choice, if they made one. It replaces fovY where the camera takes it.
     * @return That angle narrowed by its zoom, within MIN_FOV_Y and MAX_FOV_Y.
     */
    static float fieldOfView(const Camera& camera, std::optional<float> playerFov) {
        const float own = camera.takesPlayerFov && playerFov ? *playerFov : camera.fovY;
        return glm::clamp(own * camera.zoom, MIN_FOV_Y, MAX_FOV_Y);
    }

    /**
     * @brief The aspect that @p camera draws with, width over height.
     *
     * @p viewportAspect counts when its own is 0 or less.
     */
    static float aspectIn(const Camera& camera, float viewportAspect) {
        return camera.aspect > 0.0f ? camera.aspect : viewportAspect;
    }

    /**
     * @brief The projection matrix of a camera.
     *
     * @param camera         The camera.
     * @param viewportAspect Used when camera.aspect is 0 or less.
     * @param playerFov      As for fieldOfView().
     * @return The projection matrix.
     */
    static glm::mat4 computeProjection(const Camera& camera, float viewportAspect, std::optional<float> playerFov) {
        const float aspect = aspectIn(camera, viewportAspect);
        if (camera.projection == ProjectionType::Perspective) {
            return glm::perspective(fieldOfView(camera, playerFov), aspect, camera.zNear, camera.zFar);
        }
        const float halfWidth = camera.orthoHeight * aspect;
        return glm::ortho(
            -halfWidth,
            halfWidth,
            -camera.orthoHeight,
            camera.orthoHeight,
            camera.zNear,
            camera.zFar
        );
    }

    /**
     * @brief The projection matrix for Viewmodel meshes.
     *
     * An orthographic camera uses its ordinary one.
     *
     * @param camera         Its fieldOfView() is used when its viewmodelFovY is 0.
     * @param viewportAspect Used when camera.aspect is 0 or less.
     * @param playerFov      As for fieldOfView().
     * @return The projection matrix.
     */
    static glm::mat4 computeViewmodelProjection(const Camera& camera, float viewportAspect, std::optional<float> playerFov) {
        if (camera.projection != ProjectionType::Perspective) {
            return computeProjection(camera, viewportAspect, playerFov);
        }
        const float fovY = camera.viewmodelFovY > 0.0f ? camera.viewmodelFovY : fieldOfView(camera, playerFov);
        return glm::perspective(fovY, aspectIn(camera, viewportAspect), VIEWMODEL_Z_NEAR, camera.zFar);
    }

    /**
     * @brief The distance from a camera's eye to the corners of its near plane.
     *
     * While no wall is closer than this, the view does not cut into one.
     *
     * @param camera         The camera.
     * @param viewportAspect Used when camera.aspect is 0 or less.
     * @param playerFov      As for fieldOfView().
     * @return The distance in meters.
     */
    static float nearPlaneRadius(const Camera& camera, float viewportAspect, std::optional<float> playerFov) {
        const bool  perspective = camera.projection == ProjectionType::Perspective;
        const float halfHeight  = perspective
            ? std::tan(fieldOfView(camera, playerFov) * 0.5f) * camera.zNear
            : camera.orthoHeight;
        const float halfWidth = halfHeight * aspectIn(camera, viewportAspect);
        return glm::length(glm::vec3(halfWidth, halfHeight, camera.zNear));
    }
};

/**
 * @brief Decides which camera the frame looks through.
 *
 * It keeps the one it chose while that is active and has a Transform, and else takes the active one with the lowest slot.
 */
class ActiveCamera {
    public:
        ActiveCamera()  = default;
        ~ActiveCamera() = default;

        ActiveCamera(const ActiveCamera& other) = default;
        ActiveCamera& operator=(const ActiveCamera& other) = default;

        ActiveCamera(ActiveCamera && other) = default;
        ActiveCamera& operator=(ActiveCamera && other) = default;

    public:
        /**
         * @brief The active camera of a scene.
         *
         * @param scene When its Scene::epoch() is new, the remembered camera is forgotten.
         * @return The camera, or null when none is active.
         */
        EntityId of(const Scene& scene);

    private:
        EntityId m_held{};
        uint64_t m_epoch = 0;  ///< The Scene::epoch() in which m_held was chosen.
};

/// What is needed to draw from a camera.
struct CameraView {
    glm::mat4 view       = glm::mat4(1.0f);
    glm::mat4 projection = glm::mat4(1.0f);
    glm::vec3 position   = glm::vec3(0.0f);  ///< The eye, in world space.
};

/**
 * @brief The view of a camera placed by hand.
 *
 * @param lens      Gives the projection. Its entity's Transform is not read.
 * @param position  The eye, in world space.
 * @param rotation  The rotation of the eye, in world space.
 * @param aspect    Used when lens.aspect is 0 or less.
 * @param playerFov As for Camera::fieldOfView().
 * @return Its view.
 */
CameraView viewThrough(
    const Camera& lens,
    const glm::vec3& position,
    const glm::quat& rotation,
    float aspect,
    std::optional<float> playerFov
);

/**
 * @brief The view of the camera on an entity, from where the entity is in the world.
 *
 * @param scene     The scene that holds the camera.
 * @param entity    The camera's entity.
 * @param aspect    Used when its Camera::aspect is 0 or less.
 * @param playerFov As for Camera::fieldOfView().
 * @return The view, or none without a Camera or a Transform.
 */
std::optional<CameraView> viewThrough(const Scene& scene, EntityId entity, float aspect, std::optional<float> playerFov);

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::ProjectionType, "Perspective", "Orthographic")

VKM_REFLECT_BEGIN(::Vkm::Engine::Camera)
    VKM_F(projection)
    VKM_F(fovY, Camera::MIN_FOV_Y, Camera::MAX_FOV_Y, "The vertical field of view")
    VKM_F(takesPlayerFov, "Draws at the player's field of view, once they chose one, in place of fovY")
    VKM_F(orthoHeight, 0.1f, 1000.0f, "Half the view's height, in meters")
    VKM_F(aspect, 0.0f, 10.0f, "Width over height; 0 follows the viewport")
    VKM_F(zNear, 0.001f, Camera::MAX_FAR, "Nearer than this is not drawn")
    VKM_F(zFar, 0.01f, Camera::MAX_FAR, "Farther than this is not drawn")
    VKM_F(active, "Whether the game may draw through it")
    VKM_F(viewmodelFovY, 0.0f, Camera::MAX_FOV_Y, "The FOV arms and a weapon draw at; 0 is the camera's")
VKM_REFLECT_END()

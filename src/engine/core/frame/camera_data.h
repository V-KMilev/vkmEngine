#pragma once

#include <glm/glm.hpp>

namespace Vkm::Engine {

/**
 * @brief The frame's camera, flattened.
 */
struct CameraData {
    glm::mat4 view           = glm::mat4(1.0f);
    glm::mat4 projection     = glm::mat4(1.0f);
    glm::mat4 viewProjection = glm::mat4(1.0f);
    glm::mat4 invProjection  = glm::mat4(1.0f);
    glm::mat4 invView        = glm::mat4(1.0f);
    glm::mat4 invViewProj    = glm::mat4(1.0f);
    glm::vec3 position       = glm::vec3(0.0f);

    glm::mat4 viewmodelViewProjection = glm::mat4(1.0f);  ///< World to clip for Viewmodel meshes (Camera::computeViewmodelProjection); `from` sets viewProjection.

    float zNear = 0.1f;     ///< From the projection.
    float zFar  = 1000.0f;  ///< From the projection.

    /**
     * @brief A camera with every derived field filled from its two matrices, so none is stale.
     *
     * @param view       World to view.
     * @param projection View to clip, perspective or orthographic.
     * @param position   The eye in world space.
     * @return The camera.
     */
    static CameraData from(const glm::mat4& view, const glm::mat4& projection, const glm::vec3& position) {
        CameraData camera;
        camera.view                    = view;
        camera.projection              = projection;
        camera.position                = position;
        camera.viewProjection          = projection * view;
        camera.viewmodelViewProjection = camera.viewProjection;
        camera.invProjection           = glm::inverse(projection);
        camera.invView                 = glm::inverse(view);
        camera.invViewProj             = glm::inverse(camera.viewProjection);

        // Ortho needs its own form: the perspective one gives it a negative zFar, which shaders/opengl/include/depth.glsl takes a log of.
        if (projection[3][3] == 0.0f) {
            camera.zNear = projection[3][2] / (projection[2][2] - 1.0f);
            camera.zFar  = projection[3][2] / (projection[2][2] + 1.0f);
        } else {
            camera.zNear = (projection[3][2] + 1.0f) / projection[2][2];
            camera.zFar  = (projection[3][2] - 1.0f) / projection[2][2];
        }
        return camera;
    }
};

} // namespace Vkm::Engine

#pragma once

#include "vkm_opengl/buffer/block.h"
#include <memory>

#include <glm/glm.hpp>

namespace Vkm::OpenGL {
}

namespace Vkm::Engine {

struct CameraData;

/**
 * @brief Everything a pass knows about the eye.
 *
 * Matches CameraBlock in shaders/opengl/include/camera.glsl, in std140, ordered so it needs no padding.
 */
struct CameraUBO {
    glm::mat4 view;
    glm::mat4 projection;
    glm::mat4 viewProjection;
    glm::mat4 invView;
    glm::mat4 invProjection;
    glm::mat4 invViewProjection;
    glm::vec4 cameraPosition;           ///< xyz = world position.
    glm::vec2 viewport;                 ///< The render target's size in pixels.
    float     zNear;
    float     zFar;
    glm::mat4 viewmodelViewProjection;
    glm::mat4 viewmodelProjection;
};

/**
 * @brief The CameraBlock UBO of one eye.
 *
 * Each eye that draws into a target of its own owns one.
 */
class GLCamera {
    public:
        GLCamera();
        ~GLCamera();

        GLCamera(const GLCamera& other) = delete;
        GLCamera& operator=(const GLCamera& other) = delete;

        GLCamera(GLCamera && other) = delete;
        GLCamera& operator=(GLCamera && other) = delete;

    public:
        /**
         * @brief Upload @p camera and bind it.
         *
         * @param camera   The eye, its derived matrices already filled.
         * @param viewport The target's size in pixels.
         */
        void update(const CameraData& camera, const glm::vec2& viewport);

        /// Bind the last update()'s block again, after another eye's.
        void bind() const;

    private:
        Vkm::OpenGL::Block<CameraUBO> m_block{"camera"};
};

} // namespace Vkm::Engine

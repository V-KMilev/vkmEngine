#pragma once

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief Draws the sky behind the scene: the procedural sky from this frame's sky-view table, with its sun, moon and stars, or an HDR sky from the baked cube.
 *
 * Its program is shared with GLSceneCapture::drawSky, so each sets every uniform it reads.
 */
class GLSkyboxPass : public GLPass {
    public:
        static constexpr float DISC_CORE = 0.8f;  ///< The share of a disc's radius, the sun's or the moon's, drawn at full brightness: it fades over the rest.

    public:
        /**
         * @brief Draw the sky with @p program.
         *
         * @param program The backend's sky program (shaders/opengl/scene/skybox), outliving this pass.
         */
        explicit GLSkyboxPass(Vkm::OpenGL::Shader& program);
        ~GLSkyboxPass() override;

        GLSkyboxPass(const GLSkyboxPass& other) = delete;
        GLSkyboxPass& operator=(const GLSkyboxPass& other) = delete;

        GLSkyboxPass(GLSkyboxPass && other) = delete;
        GLSkyboxPass& operator=(GLSkyboxPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Vkm::OpenGL::Shader& m_shader;
};

} // namespace Vkm::Engine

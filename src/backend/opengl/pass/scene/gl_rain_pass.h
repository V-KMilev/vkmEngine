#pragma once

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief Draws the rain round the eye: the drops in the air, and the droplets that jump where they land.
 *
 * Nothing of it is kept. Each drop's place follows from its number and the time (shaders/opengl/scene/rain).
 */
class GLRainPass : public GLPass {
    public:
        static constexpr int   DROPLETS    = 4;      ///< How many leap from where one drop lands.
        static constexpr float SPLASH_LIFE = 0.24f;  ///< How long they are seen, in seconds.

    public:
        GLRainPass();
        ~GLRainPass() override;

        GLRainPass(const GLRainPass& other) = delete;
        GLRainPass& operator=(const GLRainPass& other) = delete;

        GLRainPass(GLRainPass && other) = delete;
        GLRainPass& operator=(GLRainPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Vkm::OpenGL::Shader m_shader;  ///< The drops, and the droplets off the ground.
};

} // namespace Vkm::Engine

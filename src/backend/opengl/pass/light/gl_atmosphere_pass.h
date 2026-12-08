#pragma once

#include "vkm_opengl/shader/compute_shader.h"

#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief The procedural sky's per-frame tables (Hillaire 2020): the sky-view table the skybox draws, and the aerial-perspective volume that bindFog() lends lit passes.
 */
class GLAtmospherePass : public GLPass {
    public:
        GLAtmospherePass();
        ~GLAtmospherePass() override;

        GLAtmospherePass(const GLAtmospherePass& other) = delete;
        GLAtmospherePass& operator=(const GLAtmospherePass& other) = delete;

        GLAtmospherePass(GLAtmospherePass && other) = delete;
        GLAtmospherePass& operator=(GLAtmospherePass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Vkm::OpenGL::ComputeShader m_skyView;
        Vkm::OpenGL::ComputeShader m_aerialPerspective;
};

} // namespace Vkm::Engine

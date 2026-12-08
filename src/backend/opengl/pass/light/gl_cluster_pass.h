#pragma once

#include "vkm_opengl/shader/compute_shader.h"

#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief Forward+ cull: which lights and reflection probes reach each cluster.
 *
 * Reads the light SSBO that GLBackend::render binds.
 */
class GLClusterPass : public GLPass {
    public:
        GLClusterPass();
        ~GLClusterPass() override;

        GLClusterPass(const GLClusterPass& other) = delete;
        GLClusterPass& operator=(const GLClusterPass& other) = delete;

        GLClusterPass(GLClusterPass && other) = delete;
        GLClusterPass& operator=(GLClusterPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Vkm::OpenGL::ComputeShader m_compute;
};

} // namespace Vkm::Engine

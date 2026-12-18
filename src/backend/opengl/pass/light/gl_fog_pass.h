#pragma once

#include "vkm_opengl/shader/compute_shader.h"

#include "pass/gl_pass.h"
#include "pass/light/gl_rate_cap.h"
#include "storage/light/gl_fog_volume.h"

namespace Vkm::Engine {

/**
 * @brief Froxel volumetric fog: injects each froxel's light, then marches each column front to back into the integrated volume.
 */
class GLFogPass : public GLPass {
    public:
        GLFogPass();
        ~GLFogPass() override;

        GLFogPass(const GLFogPass& other) = delete;
        GLFogPass& operator=(const GLFogPass& other) = delete;

        GLFogPass(GLFogPass && other) = delete;
        GLFogPass& operator=(GLFogPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Vkm::OpenGL::ComputeShader m_inject;
        Vkm::OpenGL::ComputeShader m_integrate;
        GLRateCap   m_cap{0.5f};      ///< Half a draw out of step with GTAO's, so the two fall on different frames.
        bool        m_drawn = false;  ///< Whether the volume holds one to read.
        GLFogVolume m_volume;         ///< Made by the first frame with fog and kept, so a fog toggle does not make it again.
};

} // namespace Vkm::Engine

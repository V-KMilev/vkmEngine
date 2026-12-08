#pragma once

#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"
#include "storage/gl_decal_bins.h"
#include "storage/gl_decal_layers.h"

namespace Vkm::Engine {

/**
 * @brief Lays the frame's decals on the surfaces the prepass drew, every box in one draw, and bins them into the cells of a grid over them for the alpha-masked and see-through surfaces, which lay them per fragment (shaders/opengl/include/decals.glsl).
 *
 * Makes GLFrameContext::decalLayers and GLFrameContext::decals, and holds their memory while the scene has decals, in sight or not.
 */
class GLDecalPass : public GLPass {
    public:
        GLDecalPass();
        ~GLDecalPass() override;

        GLDecalPass(const GLDecalPass& other) = delete;
        GLDecalPass& operator=(const GLDecalPass& other) = delete;

        GLDecalPass(GLDecalPass && other) = delete;
        GLDecalPass& operator=(GLDecalPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        /// Draws every decal's box into the layers, over the resolved depth and G-buffer.
        void layOnSurfaces(GLFrameContext& ctx);

        /// Sets each decal's bit in the cells its box may reach.
        void binCells(GLFrameContext& ctx);

    private:
        Vkm::OpenGL::Shader        m_boxes;
        Vkm::OpenGL::ComputeShader m_compute;
        GLDecalBins                m_bins;
        GLDecalLayers              m_layers;
};

} // namespace Vkm::Engine

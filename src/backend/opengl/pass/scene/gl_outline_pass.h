#pragma once

#include <vector>

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"
#include "frame/draw/gl_draw_list.h"

namespace Vkm::Engine {

/**
 * @brief The rims of the meshes an Outline asks for (RenderView::SceneLists::outlines), into the scene target after the forward pass, transparents included.
 */
class GLOutlinePass : public GLPass {
    public:
        GLOutlinePass();
        ~GLOutlinePass() override;

        GLOutlinePass(const GLOutlinePass& other) = delete;
        GLOutlinePass& operator=(const GLOutlinePass& other) = delete;

        GLOutlinePass(GLOutlinePass && other) = delete;
        GLOutlinePass& operator=(GLOutlinePass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        /// Which outlines a step draws.
        enum class Which { All, ThroughWalls };

        /// One outlined mesh's draw: a command of its own, so each takes its own width and color.
        struct Rim {
            const GLMesh* mesh     = nullptr;
            uint32_t      outline  = 0;      ///< Its place in RenderView::SceneLists::outlines.
            bool          skinned  = false;
            bool          mirrored = false;  ///< Its transform mirrors it, which turns its winding.
        };

    private:
        /**
         * @brief Draw the outlined meshes once, each pushed out by its width times @p widen, in its color times @p tint, alpha @p alpha.
         *
         * @param ctx   The frame.
         * @param which The outlines to draw.
         * @param widen 1 for the rim's mesh, 0 for the mesh itself.
         * @param tint  1 for the rim's color, 0 for black.
         * @param alpha What alpha it writes.
         */
        void drawMeshes(GLFrameContext& ctx, Which which, float widen, float tint, float alpha);

    private:
        Vkm::OpenGL::Shader m_shader;
        Vkm::OpenGL::Shader m_skinnedShader;

        std::vector<Rim> m_rims;
        GLDrawList       m_list;  ///< A command a rim, an instance each.
};

} // namespace Vkm::Engine

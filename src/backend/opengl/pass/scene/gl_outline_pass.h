#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"
#include "frame/draw/gl_draw_list.h"

namespace Vkm::Engine {

/**
 * @brief The rims of the meshes an Outline asks for (RenderView::SceneLists::outlines), into the scene target after the forward pass, transparents included.
 *
 * Each step is a multi-draw a run of rims that share a program, a winding and a page, whatever their count; each rim's width and color are read from its record.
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

        /// One outlined mesh's draw: a command and an instance of its own, which names its record.
        struct Rim {
            const GLMesh* mesh         = nullptr;
            uint32_t      outline      = 0;      ///< Its place in RenderView::SceneLists::outlines.
            bool          skinned      = false;
            bool          mirrored     = false;  ///< Its transform mirrors it, which turns its winding.
            bool          throughWalls = false;
        };

        /// A rim as the outline program reads it (OutlineRim).
        struct Record {
            glm::vec4 color{0.0f};  ///< OutlineData::color in rgb.
            uint32_t  object = 0;
            float     width  = 0.0f;
            uint32_t  pad[2] = {};
        };

        static_assert(sizeof(Record) == 32, "Record must match the std430 OutlineRim");

        /// Rims in a row that one multi-draw takes: one program, winding and page, all through walls or none.
        struct Run {
            uint32_t first = 0;
            uint32_t count = 0;
        };

    private:
        /// Sorts the frame's outlines into runs of rims and sends their draws and records; false when there is none to draw.
        bool uploadRims(GLFrameContext& ctx);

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

        std::vector<Rim>          m_rims;     ///< Sorted into their runs.
        std::vector<Record>       m_records;  ///< A rim's at its place in m_rims.
        std::vector<Run>          m_runs;
        GLDrawList                m_list;     ///< A command a rim, an instance each: its place in m_rims.
        Vkm::OpenGL::DeviceStream m_rimRecords{"outline.rims"};
};

} // namespace Vkm::Engine

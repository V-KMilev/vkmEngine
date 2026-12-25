#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_mesh.h"

namespace Vkm::Engine {

class GLInstanceBatcher;
class GLTarget;
struct InstanceDraw;
struct RenderObjects;

/**
 * @brief GPU occlusion culling of the opaque batch in two phases (RenderSettings::occlusionCulling), after Haar and Aaltonen, *GPU-Driven Rendering Pipelines*, 2015.
 */
class GLOcclusionCull {
    public:
        /// The draw lists the cull fills, each a copy of the batch's commands.
        enum class Set : uint32_t {
            Seen     = 0,  ///< What the last cull showed: the prepass's first draw.
            Revealed = 1,  ///< What this one shows that the last did not: the prepass's second.
            Shown    = 2,  ///< Everything this one shows: the forward pass's.
            Count          ///< How many. The shader has each set's number from the prelude.
        };

        /// Compile the pyramid and cull programs.
        GLOcclusionCull();
        ~GLOcclusionCull();

        GLOcclusionCull(const GLOcclusionCull& other) = delete;
        GLOcclusionCull& operator=(const GLOcclusionCull& other) = delete;

        GLOcclusionCull(GLOcclusionCull && other) = delete;
        GLOcclusionCull& operator=(GLOcclusionCull && other) = delete;

    public:
        /**
         * @brief Upload this frame's empty sets for @p batch.
         *
         * @param batch   The opaque batch, built and uploaded this frame.
         * @param objects What its instances index.
         * @return Whether there is anything to cull; false leaves the sets unusable this frame.
         */
        bool prepare(const GLInstanceBatcher& batch, const RenderObjects& objects);

        /// Fill Set::Seen: the instances the last cull showed.
        void cullSeen();

        /**
         * @brief Reduce @p scene's depth into the pyramid, then fill Set::Revealed and Set::Shown.
         *
         * @param scene  The target the prepass drew into, its depth now holding Set::Seen.
         * @param width  Its width in pixels.
         * @param height Its height in pixels.
         */
        void cullAgainst(const GLTarget& scene, uint32_t width, uint32_t height);

        /**
         * @brief Submit one of the batch's draws from set @p set, as GLInstanceBatcher::draw would.
         *
         * @param draw One of the batch's draws.
         * @param set  Which list.
         */
        void draw(const InstanceDraw& draw, Set set) const;

    private:
        /**
         * @brief Size the pyramid for a scene of @p width by @p height.
         *
         * @param width  Scene width in pixels.
         * @param height Scene height in pixels.
         */
        void ensurePyramid(uint32_t width, uint32_t height);

        /**
         * @brief Reduce @p scene's depth into every level of the pyramid.
         *
         * @param scene The target the prepass drew into.
         */
        void buildPyramid(const GLTarget& scene);

        /// Bind the batch's instances, the verdicts and the sets for a cull dispatch.
        void bindBuffers();

    private:
        Vkm::OpenGL::ComputeShader m_pyramidProgram;  ///< Depth -> the farthest-depth pyramid.
        Vkm::OpenGL::ComputeShader m_cullProgram;     ///< Instances -> the sets.

        std::vector<Vkm::OpenGL::DrawElementsIndirectCommand> m_commands;  ///< The batch's commands, emptied, once per set.

        Vkm::OpenGL::BufferSpan                           m_source;  ///< The batch's instances, where it wrote them.
        Vkm::OpenGL::Buffer m_commandBuffer;   ///< Every set's commands.
        Vkm::OpenGL::Buffer m_instanceBuffer;  ///< Every set's instances.
        Vkm::OpenGL::Buffer m_visibleBuffer;   ///< A verdict an object, this cull's.
        Vkm::OpenGL::Buffer m_lastBuffer;      ///< m_visibleBuffer as the last cull left it: an object's instances all read one verdict.

        uint32_t m_instanceCount = 0;  ///< The batch's instances; each set has room for all.
        uint32_t m_commandCount  = 0;  ///< The batch's commands; each set holds a copy.

        std::unique_ptr<Vkm::OpenGL::Texture> m_pyramid;  ///< Farthest depth, half the scene, every level.
};

} // namespace Vkm::Engine

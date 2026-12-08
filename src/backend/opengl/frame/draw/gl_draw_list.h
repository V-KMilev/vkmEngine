#pragma once

#include <cstdint>
#include <vector>

#include "vkm_opengl/buffer/stream_ring.h"

#include "asset/gl_mesh.h"

namespace Vkm::Engine {

inline constexpr uint32_t INSTANCE_OBJECT_BITS = 24;        ///< An instance holds its object's index in the bits under this, and its fade (shaders/opengl/scene/forward/fade.glsl) in the bits above; none above is drawn whole.
inline constexpr uint32_t INSTANCE_OBJECT_MASK = (1u << INSTANCE_OBJECT_BITS) - 1u;
inline constexpr uint32_t INSTANCE_FADE_STEPS  = 128;       ///< Steps of the fade: the share of its samples an instance gives up.
inline constexpr uint32_t INSTANCE_FADES_IN    = 1u << 31;  ///< The level fading in, drawn on the samples the other gives up.
static_assert(
    (INSTANCE_FADE_STEPS << INSTANCE_OBJECT_BITS) == INSTANCE_FADES_IN,
    "a fade fills the bits between the object and the top"
);

/**
 * @brief The two lists a multi-draw reads: instances, and the commands that slice them, one for each run of instances that share a mesh.
 */
class GLDrawList {
    public:
        GLDrawList();
        ~GLDrawList();

        GLDrawList(const GLDrawList& other) = delete;
        GLDrawList& operator=(const GLDrawList& other) = delete;

        GLDrawList(GLDrawList && other) = delete;
        GLDrawList& operator=(GLDrawList && other) = delete;

    public:
        /// Empty both lists, keeping their capacity.
        void clear();

        /**
         * @brief Write both lists into @p stream, once a fill, before the frame's first draw().
         *
         * @param stream GLFrameContext::stream.
         */
        void upload(Vkm::OpenGL::StreamRing& stream);

        /**
         * @brief Submit @p count commands from @p first as one multi-draw, after upload().
         *
         * @param mesh  Any of the commands' meshes; all share its pool and page (GLMesh::page).
         * @param first Index of the first command.
         * @param count Commands to draw.
         */
        void draw(const GLMesh& mesh, uint32_t first, uint32_t count) const;

        /// One instance per draw of an object (INSTANCE_OBJECT_BITS), in the commands' order.
        std::vector<uint32_t>& instances() { return m_instances; }
        const std::vector<uint32_t>& instances() const { return m_instances; }

        /// The instances where upload() wrote them; empty before the first.
        const Vkm::OpenGL::BufferSpan& instanceSpan() const { return m_instanceSpan; }

        /// One command per run of instances sharing a mesh.
        std::vector<Vkm::OpenGL::DrawElementsIndirectCommand>& commands() { return m_commands; }
        const std::vector<Vkm::OpenGL::DrawElementsIndirectCommand>& commands() const { return m_commands; }

    private:
        std::vector<uint32_t>                                 m_instances;
        std::vector<Vkm::OpenGL::DrawElementsIndirectCommand> m_commands;

        Vkm::OpenGL::BufferSpan m_instanceSpan;
        Vkm::OpenGL::BufferSpan m_commandSpan;
};

} // namespace Vkm::Engine

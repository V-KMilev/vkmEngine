#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/stream_ring.h"

#include "storage/gl_held_objects.h"

namespace Vkm::Engine {

struct RenderObjects;

inline constexpr uint32_t INSTANCE_FLAG_VIEWMODEL = 1u;       ///< Bit of InstanceLook::flags: drawn through the viewmodel projection.
inline constexpr uint32_t INSTANCE_FLAG_FIXED     = 2u;       ///< Bit of InstanceLook::flags: it never moves (ObjectDraw::fixed), so a decal of LandsOn::Scenery lands on it, and a box-mapped material counts from the world's origin.
inline constexpr uint32_t INSTANCE_FLAG_GROUND    = 4u;       ///< Bit of InstanceLook::flags: puddles stand on it (RenderObjects::isGround).
inline constexpr uint32_t INSTANCE_SWAY_SHIFT     = 3u;       ///< ObjectDraw::sway lies in the bits of InstanceLook::flags from here up, up to its water, in parts of INSTANCE_SWAY_ONE.
inline constexpr uint32_t INSTANCE_SWAY_MASK      = 0x1FFFu;  ///< Its bits, once shifted down.
inline constexpr float    INSTANCE_SWAY_ONE       = 4000.0f;  ///< A sway of 1. The bits reach a sway of 2, the most a material's slider gives.
inline constexpr uint32_t INSTANCE_WATER_SHIFT    = 16u;      ///< ObjectDraw::water lies in the bits of InstanceLook::flags from here up.

/// How an object is drawn beside its mesh and material, as shaders/opengl/include/objects.glsl reads it.
struct InstanceLook {
    uint32_t  flags = 0;
    glm::vec3 color{1.0f};  ///< ObjectDraw::color.
};

/**
 * @brief The objects' columns for instanced draws: model matrix, look, first bone and world box, each object at its own index.
 *
 * A draw carries only object indices.
 */
class GLObjectBuffer {
    public:
        GLObjectBuffer();
        ~GLObjectBuffer();

        GLObjectBuffer(const GLObjectBuffer& other) = delete;
        GLObjectBuffer& operator=(const GLObjectBuffer& other) = delete;

        GLObjectBuffer(GLObjectBuffer && other) = delete;
        GLObjectBuffer& operator=(GLObjectBuffer && other) = delete;

    public:
        /**
         * @brief Take the frame's objects into the copies.
         *
         * @param objects The objects this frame's index lists address.
         * @param boxed   Whether world boxes are written, for the GPU occlusion cull and the snow.
         * @param stream  GLFrameContext::stream.
         * @param paced   Leave the first fill to fill(), behind the loading screen.
         */
        void upload(
            const RenderObjects& objects,
            bool boxed,
            Vkm::OpenGL::StreamRing& stream,
            bool paced = false
        );

        /// Forget every held object, for a new world.
        void arrive() { m_held = {}; }

        /**
         * @brief Write the next piece of the objects the copies lack.
         *
         * @param objects The objects upload() took this frame.
         * @param stream  The frame's streaming memory.
         * @return The objects written; 0 once the copies are whole.
         */
        uint32_t fill(const RenderObjects& objects, Vkm::OpenGL::StreamRing& stream);

        /// The most stream bytes that @p objects objects take in all columns, alignment counted.
        static uint64_t mostBytes(size_t objects);

        /// How many of the objects the copies hold.
        const GLHeldObjects& written() const { return m_held; }

        /// Whether a column holds more than at its last grow().
        bool outgrowing() const;

        /**
         * @brief Make room ahead for the first column that outgrows: its objects over FILL_MARK, what it holds kept.
         *
         * @param stream The frame's streaming memory, which retires a buffer made again.
         */
        void grow(Vkm::OpenGL::StreamRing& stream);

        /**
         * @brief Bind the buffers to their storage points, before a pass's first instanced draw: another GLObjectBuffer may hold the same points.
         */
        void bind() const;

    private:
        /// What of an object each copy holds.
        enum Column : uint8_t { MODELS, LOOKS, SKIN_FIRST, BOXES, COLUMNS };

        /// One column, in video memory.
        struct Copy {
            Vkm::OpenGL::DeviceStream stream;
            uint32_t                  grownFor = 0;  ///< The bytes it held at the last grow().
        };

    private:
        /// Whether the last upload() wrote @p column.
        bool carries(Column column) const;

        /// Write objects [@p first, @p end) of @p column over its copy, at their own place.
        void write(
            Column column,
            const RenderObjects& objects,
            Vkm::OpenGL::StreamRing& stream,
            uint32_t first,
            uint32_t end
        );

        /// Whether @p column holds more than at its last grow().
        bool outgrows(Column column) const;

        /// The bytes of @p column's copy with every object of the last upload().
        uint32_t bytesOf(Column column) const;

    private:
        std::array<Copy, COLUMNS> m_copies{{
            {Vkm::OpenGL::DeviceStream{"object_buffer.modelStream"}},
            {Vkm::OpenGL::DeviceStream{"object_buffer.lookStream"}},
            {Vkm::OpenGL::DeviceStream{"object_buffer.skinFirstStream"}},
            {Vkm::OpenGL::DeviceStream{"object_buffer.boxStream"}},
        }};

        GLHeldObjects m_held;

        std::vector<InstanceLook> m_lookScratch;  ///< The looks of one write.
        GLObjectRuns              m_runs;         ///< The held objects this frame changed.

        bool m_boxed = false;  ///< The last upload carried world boxes.
};

} // namespace Vkm::Engine

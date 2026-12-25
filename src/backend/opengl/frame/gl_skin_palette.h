#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/stream_ring.h"

namespace Vkm::Engine {

/**
 * @brief The frame's bone palettes, end to end in one storage buffer, for skinned draws.
 *
 * Each instance carries the base of its palette.
 */
class GLSkinPalette {
    public:
        GLSkinPalette();
        ~GLSkinPalette();

        GLSkinPalette(const GLSkinPalette& other) = delete;
        GLSkinPalette& operator=(const GLSkinPalette& other) = delete;

        GLSkinPalette(GLSkinPalette && other) = delete;
        GLSkinPalette& operator=(GLSkinPalette && other) = delete;

    public:
        /**
         * @brief Write this frame's palettes into @p stream.
         *
         * @param matrices RenderView::SceneLists::skinMatrices; null when nothing is posed.
         * @param stream   GLFrameContext::stream.
         */
        void update(const std::vector<glm::mat4>* matrices, Vkm::OpenGL::StreamRing& stream);

        /**
         * @brief Bind the palettes to their SSBO point.
         *
         * Binds nothing on a frame that posed nothing.
         */
        void bind() const;

        /// Matrices uploaded this frame.
        uint32_t count() const { return m_count; }

    private:
        Vkm::OpenGL::DeviceStream m_device{"skin_palette.device"};
        uint32_t                  m_count = 0;
};

} // namespace Vkm::Engine

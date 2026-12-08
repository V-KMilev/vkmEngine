#pragma once

#include <array>
#include <cstdint>

#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

namespace Vkm::Engine {

class GLSpentTextures;

/**
 * @brief What the frame's decals lay on the surfaces the prepass drew, a pixel each at the scene's size: their color, normal, and roughness, metallic and occlusion, each a sum of layers premultiplied in rgb and the share of the surface they cover in alpha.
 *
 * GLDecalPass draws the boxes into it; the forward programs read it for their opaque bucket (shaders/opengl/include/decals.glsl).
 */
class GLDecalLayers {
    public:
        GLDecalLayers();
        ~GLDecalLayers();

        GLDecalLayers(const GLDecalLayers& other) = delete;
        GLDecalLayers& operator=(const GLDecalLayers& other) = delete;

        GLDecalLayers(GLDecalLayers && other) = delete;
        GLDecalLayers& operator=(GLDecalLayers && other) = delete;

    public:
        /**
         * @brief Allocates the layers at this size; nothing changes at the size they have.
         *
         * @param width  Width in pixels, the scene's.
         * @param height Height in pixels.
         */
        void resize(uint32_t width, uint32_t height);

        /// Gives the layers to @p spent; the next resize allocates them again.
        void release(GLSpentTextures& spent);

        /// Binds them for the boxes to draw into, cleared to no decal, at the scene's viewport.
        void bindForLaying();

        /// Binds them to image units 0, 1 and 2 for the forward programs to read.
        void bindImages() const;

    private:
        static constexpr size_t LAYERS = 3;  ///< Color, normal, and roughness, metallic and occlusion.

        std::array<Vkm::OpenGL::Texture, LAYERS> m_layers;
        Vkm::OpenGL::FrameBuffer                 m_fbo{"decal_layers.fbo"};
        uint32_t                                 m_width  = 0;
        uint32_t                                 m_height = 0;
};

} // namespace Vkm::Engine

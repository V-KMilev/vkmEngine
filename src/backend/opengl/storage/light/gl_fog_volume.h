#pragma once

#include <cstdint>
#include <memory>

#include "vkm_opengl/core/gl.h"

namespace Vkm::OpenGL {
    class Texture;
}

namespace Vkm::Engine {

class GLSpentTextures;

/**
 * @brief The froxel fog volume: two 3D textures aligned to the view frustum.
 *
 * The scatter volume holds in-scattered light (rgb) and extinction (a); the integrated volume holds the scattering accumulated front to back (rgb) and transmittance (a). The fog pass allocates them on a frame with fog and lets go of them on one without.
 */
class GLFogVolume {
    public:
        GLFogVolume();
        ~GLFogVolume();

        GLFogVolume(const GLFogVolume& other) = delete;
        GLFogVolume& operator=(const GLFogVolume& other) = delete;

        GLFogVolume(GLFogVolume && other) = delete;
        GLFogVolume& operator=(GLFogVolume && other) = delete;

    public:
        /**
         * @brief Allocates the two froxel 3D textures; nothing changes when the dimensions match.
         *
         * Needs a live GL context.
         *
         * @param x Froxels across the screen.
         * @param y Froxels down it.
         * @param z Depth slices.
         */
        void resize(uint32_t x, uint32_t y, uint32_t z);

        /// Give both textures to @p spent; the next resize() makes them again.
        void release(GLSpentTextures& spent);

        /**
         * @brief Binds the scatter volume as a compute image.
         *
         * @param unit   Image unit to bind on.
         * @param access GL access flag.
         */
        void bindScatterImage(uint32_t unit, GLenum access) const;

        /**
         * @brief Binds the integrated volume as a compute image.
         *
         * @param unit   Image unit to bind on.
         * @param access GL access flag.
         */
        void bindIntegratedImage(uint32_t unit, GLenum access) const;

        /**
         * @brief Binds the integrated volume for sampling.
         *
         * @param slot Texture unit (sampler3D).
         */
        void bindIntegratedSlot(uint32_t slot) const;

        /**
         * @brief How far from the eye the slices reach: the far bound of the last one.
         *
         * A point beyond reads the last slice.
         */
        float depth() const { return m_depth; }

        /**
         * @brief Records how far this frame's slices reach.
         *
         * @param depth View depth of the last slice's far bound, in meters.
         */
        void setDepth(float depth) { m_depth = depth; }

    private:
        std::unique_ptr<Vkm::OpenGL::Texture> m_scatter;
        std::unique_ptr<Vkm::OpenGL::Texture> m_integrated;
        float                                 m_depth = 1.0f;
};

} // namespace Vkm::Engine

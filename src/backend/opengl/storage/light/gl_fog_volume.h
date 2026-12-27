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
 * The scatter volume holds in-scattered light (rgb) and extinction (a); the integrated volume holds the scattering accumulated front to back (rgb) and transmittance (a). Each holds its slices twice over: of all the air, and behind them of the fog alone that lies under a roof too. The fog pass allocates them on a frame with fog and lets go of them on one without.
 */
class GLFogVolume {
    public:
        static constexpr uint32_t ACROSS = 96;       ///< Froxels across the screen.
        static constexpr uint32_t DOWN   = 54;
        static constexpr uint32_t SLICES = 48;       ///< In depth, each thicker than the one before it by the same share.
        static constexpr float    FIRST  = 0.5f;     ///< The view depth the first begins at, in meters.
        static constexpr float    REACH  = 3000.0f;  ///< And the last ends at: what lies farther off in the thinnest fog is hidden, or nearly.

    public:
        GLFogVolume();
        ~GLFogVolume();

        GLFogVolume(const GLFogVolume& other) = delete;
        GLFogVolume& operator=(const GLFogVolume& other) = delete;

        GLFogVolume(GLFogVolume && other) = delete;
        GLFogVolume& operator=(GLFogVolume && other) = delete;

    public:
        /// Allocates both textures, unless they are there.
        void make();

        /// Give both textures to @p spent; the next make() makes them again.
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

    private:
        std::unique_ptr<Vkm::OpenGL::Texture> m_scatter;
        std::unique_ptr<Vkm::OpenGL::Texture> m_integrated;
};

} // namespace Vkm::Engine

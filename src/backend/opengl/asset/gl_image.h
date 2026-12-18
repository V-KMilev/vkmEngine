#pragma once

#include "vkm_opengl/texture/texture.h"

namespace Vkm::Engine {

struct TextureAsset;
struct FontAsset;

/**
 * @brief An image the backend reads alone, a 2D texture of its own: an engine image or a font's SDF atlas.
 */
class GLImage {
    public:
        /// Upload @p texture whole; without pixels, no texture, which samples black.
        explicit GLImage(const TextureAsset& texture);

        /// Upload @p font's atlas, its few levels built; without pixels, no texture.
        explicit GLImage(const FontAsset& font);

    public:
        const Vkm::OpenGL::Texture& texture() const { return m_texture; }

        /// Whether it had pixels.
        bool hasPixels() const { return m_texture.id() != 0; }

    private:
        Vkm::OpenGL::Texture m_texture;
};

} // namespace Vkm::Engine

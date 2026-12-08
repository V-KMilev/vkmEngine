#pragma once

#include <cstdint>
#include <future>
#include <optional>

#include <glm/glm.hpp>

#include "asset/gl_asset_texture.h"
#include "core/frame/named_image.h"
#include "core/frame_job.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

class GLTexturePages;

/// An image read by its name on a worker and put up in pieces of the frame's work, as a layer of a page (GLTexturePages): what the splash and the loading screen draw.
class GLNamedImage {
    public:
        /**
         * @brief Be @p image from now on, one with no name for none: the image before it goes, and this one is read on a worker.
         *
         * The same image again changes nothing.
         */
        void follow(const NamedImage& image);

        /**
         * @brief The next piece of putting up what the worker read: the page made for it, then rows of its levels.
         *
         * @param pages Where it goes; outlive this.
         * @return None while the worker reads, once it is up, and where this frame's uploads have used up the pages' stream.
         */
        std::optional<FrameJob::Piece> next(GLTexturePages& pages);

        /**
         * @brief Do the piece next() named.
         *
         * Called outside a pass (GLTexturePages).
         *
         * @param pages As next() was given.
         * @param most  The units it may do.
         * @return The units done, counted as the piece's meter counts.
         */
        uint64_t run(GLTexturePages& pages, uint64_t most);

        /// Whether it is still being read or put up.
        bool making() const { return m_reading.valid() || !m_read.pixelData.empty(); }

        /// Whether all of it is up; never one that did not read.
        bool shown() const { return m_texture && m_texture->written(); }

        /**
         * @brief Where its pixels are.
         *
         * Only while shown(), as is its size.
         */
        const GLTexturePlace& place() const { return m_texture->place(); }

        /// Its width and height, in texels.
        glm::vec2 size() const;

    private:
        /// What a piece counts.
        enum class Meter : uint8_t {
            Page,     ///< The page made for it, in its bytes.
            Carried,  ///< Bytes carried, rows of a level.
            Built,    ///< Texels built, rows of a level of a chain built at upload.
        };

    private:
        NamedImage                    m_image;
        std::future<TextureAsset>     m_reading;  ///< Its read on a worker, until it is done.
        TextureAsset                  m_read;     ///< What the worker read, until all of it is up.
        std::optional<GLAssetTexture> m_texture;  ///< None until read, and for one that did not read.
};

} // namespace Vkm::Engine

#pragma once

#include <cstdint>

#include "asset/gl_texture_pages.h"

namespace Vkm::Engine {

struct GridRegion;
struct TextureAsset;

/**
 * @brief GPU copy of a texture asset: a layer of a page of its kind (GLTexturePages), given back as it goes.
 */
class GLAssetTexture {
    public:
        /**
         * @brief The bytes that writing @p region of @p texture's first level again carries, its chain aside.
         *
         * @param texture The texture, as canWriteRegion() was asked of it.
         * @param region  Its texels that changed.
         * @return The region's texels within the level, at their bytes.
         */
        static uint64_t carriedBytes(const TextureAsset& texture, const GridRegion& region);

        /// The least an upload's first piece of @p texture writes: a row of its first level, of texels or blocks, in bytes.
        static uint64_t leastOf(const TextureAsset& texture);

        /**
         * @brief Whether uploading @p texture makes a page of @p pages.
         *
         * @param pages   The pages it goes in.
         * @param copy    The copy it goes into, null for one made for it.
         * @param texture The texture to upload.
         * @return True when it takes a layer of a kind no page has free.
         */
        static bool makesPage(const GLTexturePages& pages, const GLAssetTexture* copy, const TextureAsset& texture);

        /// Holds no pixels yet: begin() and put() write them into a layer of @p pages, which outlive this.
        explicit GLAssetTexture(GLTexturePages& pages);

        /// Uploads @p texture whole into a layer of @p pages, which outlive this.
        GLAssetTexture(GLTexturePages& pages, const TextureAsset& texture);
        ~GLAssetTexture();

        GLAssetTexture(const GLAssetTexture& other) = delete;
        GLAssetTexture& operator=(const GLAssetTexture& other) = delete;

        GLAssetTexture(GLAssetTexture && other) = delete;
        GLAssetTexture& operator=(GLAssetTexture && other) = delete;

    public:
        /**
         * @brief Uploads @p texture whole.
         *
         * Without pixels, nothing changes.
         */
        void update(const TextureAsset& texture);

        /// Whether update(texture, region) can write a change of @p texture in place: its layer is of its kind, the kind takes rectangles (no block format), and it carries one level.
        bool canWriteRegion(const TextureAsset& texture) const;

        /**
         * @brief Writes @p region of @p texture's first level again, and each built level below it that the region reaches.
         *
         * @param texture The texture, canWriteRegion() of it true.
         * @param region  Its texels that changed; those past its edges are none.
         */
        void update(const TextureAsset& texture, const GridRegion& region);

        /**
         * @brief Begins an upload of @p texture: into the layer held where it is of the right kind, else put() takes a new one.
         *
         * Its pixels are whole again once written().
         */
        void begin(const TextureAsset& texture);

        /// Whether the next piece builds a level of a chain built at upload, counted in texels; a carried one is counted in bytes.
        bool builds() const { return m_next.level >= m_params.mipLevels; }

        /// The least the next piece writes, as put() counts it: a row of the level going up; none once written().
        uint64_t least() const;

        /**
         * @brief Writes the next piece of @p texture: rows of the level going up, within @p most and BAND_BYTES, a row at the least.
         *
         * The first takes its layer, which may make a page.
         *
         * @param texture The asset begin() took, its pixels unchanged since.
         * @param most    What the piece may write: bytes of a level carried, texels of one built (builds()).
         * @return What it wrote, counted as @p most is: least() at the fewest, none once written().
         */
        uint64_t put(const TextureAsset& texture, uint64_t most);

        /// Whether all of an upload is written.
        bool written() const { return m_next.level == kind().levels; }

        /// Where its pixels are; no page until a first upload takes a layer.
        const GLTexturePlace& place() const { return m_place; }

        /// Whether it holds color, stored as sRGB so a read returns linear light (TextureAsset::isSrgb at the last upload).
        bool isColor() const { return isSrgbFormat(m_params.internalFormat); }

        /**
         * @brief Which upload this texture's pixels came from, unique across every upload of every kind (newUploadId).
         *
         * The handle names the asset, not its pixels.
         */
        uint64_t uploadId() const { return m_uploadId; }

    private:
        /// Where the upload under way is: the level it writes next, and its next row.
        struct Next {
            uint32_t level = 0;
            uint32_t row   = 0;  ///< Of texels, or of blocks.
        };

        /// The kind of page it goes in.
        GLTexturePages::Kind kind() const { return GLTexturePages::kindOf(m_params); }

        /// Whether it holds a layer of @p other's pages.
        bool placedAs(const GLTexturePages::Kind& other) const { return m_place.page && kind() == other; }

    private:
        GLTexturePages& m_pages;
        TextureParams   m_params;        ///< Its asset's as the last upload began: its kind and the levels it carries.
        GLTexturePlace  m_place;
        Next            m_next;          ///< Past its last level once written.
        uint64_t        m_uploadId = 0;
};

} // namespace Vkm::Engine

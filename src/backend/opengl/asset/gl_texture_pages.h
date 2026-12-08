#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/texture/texture_view.h"

#include "resource/asset/texture_params.h"

#include "asset/gl_upload_sizes.h"
#include "gl_screen_triangle.h"

namespace Vkm::Engine {

/// Where a texture asset's pixels are: a layer of one of GLTexturePages' pages.
struct GLTexturePlace {
    const Vkm::OpenGL::Texture* page  = nullptr;  ///< The page, an array texture; null for none.
    uint32_t                    layer = 0;        ///< Its layer of the page, which a shader reading it is told.

    /// Binds the page to unit @p unit; with no page, no texture, which samples black.
    void bind(uint32_t unit) const;

    bool operator==(const GLTexturePlace& other) const { return page == other.page && layer == other.layer; }
};

/**
 * @brief Every texture asset's pixels, each a layer of an array texture (a page) of textures read alike (docs/render/gpu-memory.md, "Textures").
 *
 * build(), allocate() and grow() draw and leave GL state bound, so each is called outside a pass.
 */
class GLTexturePages {
    public:
        static constexpr uint32_t MOST_LAYERS = 2048;  ///< The least GL 4.5 promises (MAX_ARRAY_TEXTURE_LAYERS).

        /// What a page's textures share: how they are stored and how they read.
        struct Kind {
            TextureInternalFormat format = TextureInternalFormat::RGBA8;
            uint32_t              width  = 0;
            uint32_t              height = 0;
            uint32_t              levels = 1;                           ///< Every level the GPU holds, a chain built at upload included.
            TextureWrapMode       wrapS  = TextureWrapMode::ClampToEdge;
            TextureWrapMode       wrapT  = TextureWrapMode::ClampToEdge;
            TextureFilterOverride filter = TextureFilterOverride::None;

            bool operator==(const Kind& other) const {
                return format == other.format && width == other.width && height == other.height && levels == other.levels
                    && wrapS == other.wrapS && wrapT == other.wrapT && filter == other.filter;
            }
            bool operator!=(const Kind& other) const { return !(*this == other); }
        };

        /**
         * @brief The kind a texture of @p params goes in.
         *
         * @param params Its stored shape and how it reads.
         * @return Its kind.
         */
        static Kind kindOf(const TextureParams& params);

        /**
         * @brief How many layers a page of @p kind holds at the most: MOST_LAYERS, and as many as PAGE_BYTES holds, one at the least.
         *
         * @param kind The kind asked about.
         * @return Its pages' cap.
         */
        static uint32_t mostLayers(const Kind& kind);

        /**
         * @brief The bytes a layer of @p kind takes, every level of it, at what the GPU holds.
         *
         * @param kind The kind asked about.
         * @return Its layer's bytes.
         */
        static uint64_t layerBytes(const Kind& kind);

        /**
         * @brief Makes no page yet, and the stream every write goes through.
         *
         * Pages sample at @p anisotropy until setAnisotropy().
         *
         * @param anisotropy The frame's anisotropy (RenderSettings::textureAnisotropy).
         * @param levels     What build() draws a level with (GLAssetPrograms::levels); outlives the pages.
         */
        GLTexturePages(float anisotropy, Vkm::OpenGL::Shader& levels);
        ~GLTexturePages();

        GLTexturePages(const GLTexturePages& other) = delete;
        GLTexturePages& operator=(const GLTexturePages& other) = delete;

        GLTexturePages(GLTexturePages && other) = delete;
        GLTexturePages& operator=(GLTexturePages && other) = delete;

    public:
        /**
         * @brief Allocates a layer of a page of @p kind: a free one, or the first of a new page.
         *
         * @param kind What the texture it is for is.
         * @return Its place, which holds nothing until write() or build() fills it.
         */
        GLTexturePlace allocate(const Kind& kind);

        /// Frees the layer @p place names RETIRE_FRAMES frame ends on (endFrame()).
        void release(const GLTexturePlace& place);

        /**
         * @brief Ends the frame: turns the stream and frees the layers released RETIRE_FRAMES frame ends ago.
         *
         * A page left empty goes too, unless its kind would be crowded without it.
         */
        void endFrame();

        /**
         * @brief The most stream bytes @p writes writes of @p bytes together take, each but the last padded as the stream aligns a span.
         *
         * @param bytes  The bytes written, every write's together.
         * @param writes How many writes carry them, one at the least.
         * @return The bytes, the padding with them.
         */
        static uint64_t streamedBytes(uint64_t bytes, uint32_t writes);

        /**
         * @brief Whether the open region of the stream holds @p writes writes of @p bytes together (streamedBytes()).
         *
         * @param bytes  The bytes written, every write's together.
         * @param writes How many writes carry them, one at the least.
         * @return False where they would turn it.
         */
        bool fits(uint64_t bytes, uint32_t writes) const;

        /// Whether the next allocate() of @p kind makes a page.
        bool grows(const Kind& kind) const;

        /// A kind whose layers are taken past FILL_MARK, for grow() to make its next page; none while none is.
        std::optional<Kind> crowded() const;

        /// The bytes of the page grow() makes of @p kind.
        uint64_t pageBytes(const Kind& kind) const;

        /// Makes a page of @p kind, its layers free for allocate(): as many as the kind's pages hold together, one at the least.
        void grow(const Kind& kind);

        /**
         * @brief Writes a rectangle of one level of @p place's layer from @p pixels.
         *
         * @param place  A place allocate() gave.
         * @param region The level and the rectangle, whole blocks of a block-compressed kind; its layer is the place's.
         * @param pixels Its rows from the first, in the kind's channels (uploadLayoutOf) or blocks.
         * @param width  The texels a row of @p pixels spans: the rectangle's own, or the level's it lies in.
         */
        void write(const GLTexturePlace& place, const Vkm::OpenGL::TextureRegion& region, const uint8_t* pixels, uint32_t width);

        /**
         * @brief Draws a rectangle of one level of @p place's layer from the level above, each texel the mean of the area under it, in linear light.
         *
         * @param place  A place allocate() gave, of a kind not block-compressed.
         * @param region The level drawn, 1 or more, and the rectangle of it; its layer is the place's.
         */
        void build(const GLTexturePlace& place, Vkm::OpenGL::TextureRegion region);

        /// Samples every page at @p anisotropy: a color page takes it, the others up to MAX_DATA_ANISOTROPY.
        void setAnisotropy(float anisotropy);

        /// The anisotropy last given.
        float anisotropy() const { return m_anisotropy; }

        /// How many pages there are, every kind's.
        size_t pageCount() const { return m_pages.size(); }

        /// How many layers @p kind's pages hold together, allocated or free.
        uint32_t layersOf(const Kind& kind) const;

    private:
        /// One array texture, and which of its layers are free.
        struct Page {
            Kind                                  kind;
            Vkm::OpenGL::Texture                  texture;
            std::vector<uint32_t>                 free;    ///< Layers no texture holds; the last is allocated next.
            std::vector<Vkm::OpenGL::TextureView> levels;  ///< Each level but the last alone, which build() draws the next from; none for a block-compressed kind.
        };

        /// A released layer, held until no frame in flight draws it.
        struct Retired {
            GLTexturePlace place;
            uint32_t       framesLeft = RETIRE_FRAMES;  ///< Frame ends until it is free.
        };

        /// How @p kind reads at @p anisotropy.
        static Vkm::OpenGL::Sampling samplingOf(const Kind& kind, float anisotropy);

        /// Makes a page of @p kind, every layer free.
        Page& makePage(const Kind& kind);

        /// Frees @p place's layer, and its page once empty, unless its kind would be crowded without it.
        void giveBack(const GLTexturePlace& place);

        /**
         * @brief Whether @p kind's layers are taken past FILL_MARK, counting its pages but @p without.
         *
         * A kind of one layer, or whose page holds one layer, never is.
         */
        bool crowdedWithout(const Kind& kind, const Page* without) const;

        /// Lists @p kind in m_crowded while crowdedWithout() it.
        void noteCrowded(const Kind& kind);

        /// Puts @p bytes of @p pixels in the stream for one upload: in the open region, or the next where they do not fit.
        Vkm::OpenGL::BufferSpan stream(const uint8_t* pixels, uint32_t bytes);

        /// The page @p place is a layer of; the end for a place of none of these.
        std::vector<std::unique_ptr<Page>>::iterator pageOf(const GLTexturePlace& place);

    private:
        std::vector<std::unique_ptr<Page>> m_pages;       ///< Every kind's, in the order made. A place points at its page, so a page never moves.
        float                              m_anisotropy;  ///< What a new page samples at.
        Vkm::OpenGL::Shader&               m_levels;      ///< Draws a level from the one above (build()); borrowed.
        Vkm::OpenGL::FrameBuffer           m_target;      ///< The level build() draws, of a layer of a page.
        GLScreenTriangle                   m_triangle;
        Vkm::OpenGL::StreamRing            m_stream;      ///< What a write goes through: REGION_BANDS bands a region, made with the pages, never grown.
        std::vector<Kind>                  m_crowded;     ///< The kinds crowded() answers, the first listed first.
        std::vector<Retired>               m_retired;     ///< What release() let go of, the first first.
        std::vector<uint8_t>               m_packed;      ///< A band of a write narrower than its pixels' rows, packed for the stream; kept between writes.
};

} // namespace Vkm::Engine

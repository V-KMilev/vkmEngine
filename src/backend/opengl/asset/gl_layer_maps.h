#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/texture/texture_view.h"

#include "asset/gl_spent_textures.h"
#include "asset/gl_texture_pages.h"

namespace Vkm::OpenGL {
    class ComputeShader;
}

namespace Vkm::Engine {

/**
 * @brief Materials' maps copied into two array textures, a layer per material, so that one draw reads any of them: a layered material's layers (MaterialAsset::layers), or the frame's decals' materials.
 *
 * A draw never reads a layer without its map.
 */
class GLLayerMaps {
    public:
        /// What the arrays serve, which decides their size, how they are read, and what the color array's alpha holds.
        enum class Use : uint8_t {
            Layers,  ///< A layered material's MaterialAsset::MAX_LAYERS layers, each array at its largest map's size, tiled.
            Decals,  ///< Decals' materials, any number, each array within PAGE_BYTES, read once across a box.
        };

        static constexpr size_t COLOR   = 0;  ///< The array of the albedo maps, kept sRGB-encoded, with a layer's occlusion in alpha, or a decal's shape: its albedo map's alpha.
        static constexpr size_t SURFACE = 1;  ///< The array of the normal maps' x and y, with roughness and metallic beside them.
        static constexpr size_t ARRAYS  = 2;

        /// What a fill writes: LAYER_COPY_* in the shader prelude.
        enum class Copy : int {
            LayerColor,  ///< COLOR of a layered material's layer.
            DecalColor,  ///< COLOR of a decal's material.
            Surface,     ///< SURFACE of either.
            Count
        };

        /// One map a layer reads, as GLAssetMirror holds it.
        struct Map {
            GLTexturePlace place;       ///< Its page and layer; no page where the layer has no map, or its map no pixels yet.
            uint64_t       upload = 0;  ///< Which upload its pixels came from (GLAssetTexture::uploadId).
        };

        /// One layer's maps.
        struct Layer {
            Map  albedo;
            Map  normal;
            Map  surface;
            bool gltfSurface = false;  ///< surface is glTF's roughness/metallic map, not the combined one
        };

        /// Every layer's maps; a layered material's are MaterialAsset::MAX_LAYERS.
        using Layers = std::vector<Layer>;

        /// Which of its material's maps a layer holds.
        struct Held {
            bool albedo  = false;
            bool normal  = false;
            bool surface = false;
        };

        /// A piece of work on the arrays: one made for its maps' size, or a layer of one filled.
        struct Work {
            size_t                  array  = 0;  ///< Which, in the order of the arrays.
            std::optional<uint32_t> layer;       ///< The layer filled; none where the array is made.
            uint64_t                texels = 0;  ///< Those of the layer's whole chain; every layer's where the array is made.
            uint64_t                last   = 0;  ///< When the layer was last filled, a number rising with each fill of any material's (newUploadId); for an array made for another size, the oldest fill of the one drawn; 0 for never.
        };

    public:
        explicit GLLayerMaps(Use use);
        ~GLLayerMaps();

        GLLayerMaps(const GLLayerMaps& other) = delete;
        GLLayerMaps& operator=(const GLLayerMaps& other) = delete;

        GLLayerMaps(GLLayerMaps && other) = delete;
        GLLayerMaps& operator=(GLLayerMaps && other) = delete;

    public:
        /**
         * @brief The next piece of work @p layers leave on the arrays: what was never filled first, then what was filled longest ago of what its maps changed since.
         *
         * So a map that changes every frame holds back no other.
         *
         * @param layers Each layer's maps as they are now.
         * @return None once the arrays are filled from @p layers.
         */
        std::optional<Work> next(const Layers& layers) const;

        /**
         * @brief Does @p work, as next() named it from @p layers.
         *
         * @param work       What to do.
         * @param layers     Each layer's maps, as next() was given them.
         * @param copy       The layer copy program (shaders/opengl/offline/layer_maps).
         * @param anisotropy The frame's (RenderSettings::textureAnisotropy), for an array made.
         * @param spent      Takes the array that one of another size replaces.
         */
        void run(
            const Work& work,
            const Layers& layers,
            Vkm::OpenGL::ComputeShader& copy,
            float anisotropy,
            GLSpentTextures& spent
        );

        /// Makes and fills every array from @p layers now.
        void build(const Layers& layers, Vkm::OpenGL::ComputeShader& copy, float anisotropy, GLSpentTextures& spent);

        /// Gives every array to @p spent; none is made after.
        void spend(GLSpentTextures& spent);

        /// Whether every array was filled whole once, so a draw reads each layer's maps, if not yet their newest.
        bool isFilled() const;

        /// A number for what the arrays drawn hold; it changes with any fill or replaced array.
        uint64_t look() const;

        /// The maps layer @p layer of the arrays drawn holds; none where it was not filled since they were made, or since forget().
        Held mapsAt(uint32_t layer) const;

        /// Has layer @p layer hold no map until it is filled again, as it goes to another material.
        void forget(uint32_t layer);

        /// Samples the arrays at @p anisotropy: COLOR takes it, SURFACE up to MAX_DATA_ANISOTROPY.
        void setAnisotropy(float anisotropy);

        /**
         * @brief Binds the arrays to the units the programs reading them read: the LAYERED programs, or the forward programs' decals.
         *
         * @param neutral Arrays of layers without maps (GLAssetMirror::neutralMaps()), which stand in for an array not whole yet.
         */
        void bind(const GLLayerMaps& neutral) const;

    private:
        /// The maps a layer of one array is filled from: the first its rgb or its red and green, the second what lies beside them.
        using Sources = std::array<Map, 2>;

        /// The upload each of a layer's Sources came from; 0 for one it has none of.
        using Uploads = std::array<uint64_t, 2>;

        /// What a layer of an array was filled from, and when.
        struct Filled {
            Uploads  uploads{};
            uint64_t at = 0;  ///< See Work::last; 0 while it is unfilled.
        };

        /// One of the arrays.
        struct Array {
            Vkm::OpenGL::Texture     texture;
            Vkm::OpenGL::TextureView colors;  ///< COLOR's sRGB read; none for SURFACE.
            std::vector<Filled>      layers;  ///< What each layer of it was filled from.

            bool isMade() const { return texture.id() != 0; }
            /// When the layer of it filled the longest ago was (Work::last); 0 while one is unfilled.
            uint64_t oldest() const;

            bool isFilled() const { return isMade() && oldest() != 0; }
        };

    private:
        /// The layers an array takes for @p layers: a layered material's fixed count, or the decals' as a power of two, so they change only when the count doubles.
        uint32_t layerCount(const Layers& layers) const;

        /// What layer @p layer of array @p array is filled from; no maps for a layer past @p layers.
        Sources sourcesOf(size_t array, const Layers& layers, uint32_t layer) const;

        /// The uploads @p sources came from.
        static Uploads uploadsOf(const Sources& sources);

        /// The size of the largest map array @p array is filled from; the least an array takes where there is none.
        glm::uvec2 largestOf(size_t array, const Layers& layers) const;

        /// The size array @p array takes for @p layers: the largest map's, and for decals the largest power of two below that at which the array fits PAGE_BYTES.
        glm::uvec2 sizeOf(size_t array, const Layers& layers) const;

        /**
         * @brief Makes array @p array for @p layers, at sizeOf() and every layer unfilled.
         *
         * @param array      Which.
         * @param layers     Each layer's maps.
         * @param anisotropy The frame's.
         */
        Array make(size_t array, const Layers& layers, float anisotropy) const;

        /**
         * @brief Fills every level of layer @p layer of @p texture.
         *
         * @param texture The array, sized.
         * @param array   Which it is.
         * @param sources The layer's maps.
         * @param layer   The layer filled.
         * @param copy    The layer copy program.
         */
        void fillLayer(
            const Vkm::OpenGL::Texture& texture,
            size_t array,
            const Sources& sources,
            uint32_t layer,
            Vkm::OpenGL::ComputeShader& copy
        ) const;

    private:
        Use                       m_use;
        std::array<Array, ARRAYS> m_drawn;               ///< Each whole, or not made yet.
        std::array<Array, ARRAYS> m_coming;              ///< Replaces the one drawn once whole; not made while none is on its way.
        bool                      m_saidShrunk = false;  ///< Whether decals' maps drawn smaller than they are were logged.
};

} // namespace Vkm::Engine

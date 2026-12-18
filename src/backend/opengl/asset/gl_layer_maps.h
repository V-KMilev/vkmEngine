#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/texture/texture_view.h"

#include "asset/gl_spent_textures.h"
#include "asset/gl_texture_pages.h"
#include "resource/asset/material_asset.h"

namespace Vkm::OpenGL {
    class ComputeShader;
}

namespace Vkm::Engine {

/**
 * @brief A layered material's layers' maps (MaterialAsset::layers): an array texture apiece for the albedo, the normal and the AO/roughness/metallic maps, a layer per material layer. A draw never reads a layer without its map.
 */
class GLLayerMaps {
    public:
        static constexpr size_t ARRAYS = 3;  ///< In the order they are made and filled: albedo, normal, AO/roughness/metallic.

        /// What a source map holds, so what of it a layer keeps: LAYER_COPY_* in the shader prelude.
        enum class Copy : int {
            Fill,                 ///< No map: a constant.
            Albedo,               ///< An albedo map, kept sRGB-encoded.
            Normal,               ///< A tangent-space normal map's x and y.
            AoRoughnessMetallic,  ///< The engine's combined map.
            RoughnessMetallic,    ///< glTF's: roughness in green, metallic in blue, no occlusion.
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

        /// Every layer's maps.
        using Layers = std::array<Layer, MaterialAsset::MAX_LAYERS>;

        /// A piece of work on the arrays: one made for its maps' size, or a layer of one filled.
        struct Work {
            size_t                  array  = 0;  ///< Which, in the order of ARRAYS.
            std::optional<uint32_t> layer;       ///< The layer filled; none where the array is made.
            uint64_t                texels = 0;  ///< Those of the layer's whole chain; every layer's where the array is made.
            uint64_t                last   = 0;  ///< When the layer was last filled, a number rising with each fill of any material's (newUploadId); for an array made for another size, the oldest fill of the one drawn; 0 for never.
        };

    public:
        GLLayerMaps();
        ~GLLayerMaps();

        GLLayerMaps(const GLLayerMaps& other) = delete;
        GLLayerMaps& operator=(const GLLayerMaps& other) = delete;

        GLLayerMaps(GLLayerMaps && other) = delete;
        GLLayerMaps& operator=(GLLayerMaps && other) = delete;

    public:
        /**
         * @brief The next piece of work @p layers leave on the arrays: what was never filled first, then what was filled longest ago of what its maps changed since. So a map that changes every frame holds back no other.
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

        /// Samples the arrays at @p anisotropy: the color array takes it, the others up to MAX_DATA_ANISOTROPY.
        void setAnisotropy(float anisotropy);

        /**
         * @brief Binds the arrays to the units the LAYERED programs read.
         *
         * @param neutral Arrays of layers without maps (GLAssetMirror::neutralMaps()), which stand in for an array not whole yet.
         */
        void bind(const GLLayerMaps& neutral) const;

    private:
        /// The maps one array is filled from, what each holds, and what fills a layer without one.
        struct Fill {
            std::array<Map, MaterialAsset::MAX_LAYERS>  sources{};
            std::array<Copy, MaterialAsset::MAX_LAYERS> copies{};
            float empty[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            bool  color    = false;  ///< Albedo, kept sRGB-encoded; the rest are data.
        };

        /// What a layer of an array was filled from, and when.
        struct Filled {
            uint64_t upload = 0;           ///< Its map's (Map::upload), 0 for none.
            Copy     copy   = Copy::Fill;
            uint64_t at     = 0;           ///< See Work::last; 0 while it is unfilled.
        };

        /// An array texture of the layers' maps of one kind.
        struct Array {
            Vkm::OpenGL::Texture                          texture;
            Vkm::OpenGL::TextureView                      colors;   ///< Its sRGB read, where it holds color; none for another.
            std::array<Filled, MaterialAsset::MAX_LAYERS> layers;   ///< What each layer of it was filled from.

            bool isMade() const { return texture.id() != 0; }
            /// When the layer of it filled the longest ago was (Work::last); 0 while one is unfilled.
            uint64_t oldest() const;

            bool isFilled() const { return oldest() != 0; }
        };

    private:
        /// What each array is filled from by @p layers.
        static std::array<Fill, ARRAYS> fillsOf(const Layers& layers);

        /// What layer @p layer of an array is filled from by @p fill, filled now.
        static Filled filledFrom(const Fill& fill, uint32_t layer);

        /// Whether @p filled is of another map than @p fill has for layer @p layer.
        static bool isStale(const Filled& filled, const Fill& fill, uint32_t layer);

        /// The size an array filled from @p fill takes: its largest map's.
        static glm::uvec2 sizeOf(const Fill& fill);

        /**
         * @brief Makes an array at @p fill's size (sizeOf()), every layer unfilled.
         *
         * @param fill       Its sources.
         * @param anisotropy What it is sampled with.
         */
        static Array make(const Fill& fill, float anisotropy);

        /**
         * @brief Fills every level of layer @p layer of @p array from @p fill.
         *
         * @param array The array, sized.
         * @param fill  Its sources.
         * @param layer The layer filled.
         * @param copy  The layer copy program.
         */
        static void fillLayer(
            const Vkm::OpenGL::Texture& array,
            const Fill& fill,
            uint32_t layer,
            Vkm::OpenGL::ComputeShader& copy
        );

    private:
        std::array<Array, ARRAYS> m_drawn;   ///< Albedo, normal, AO/roughness/metallic: each whole, or not made yet.
        std::array<Array, ARRAYS> m_coming;  ///< Replaces the one drawn once whole; not made while none is on its way.
};

} // namespace Vkm::Engine

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/buffer.h"

#include "asset/gl_layer_maps.h"
#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "resource/asset/material_asset.h"

namespace Vkm::OpenGL {
    class StreamRing;
}

namespace Vkm::Engine {

class GLAssetMirror;

#define VKM_MATERIAL_MAP_UNIT(key, member, slot, usage) GLBindings::TextureSlots::slot,
inline constexpr uint32_t MATERIAL_MAP_UNITS = std::max({VKM_MATERIAL_MAPS(VKM_MATERIAL_MAP_UNIT)}) + 1;  ///< The texture units a material's maps take: up to the highest's.
#undef VKM_MATERIAL_MAP_UNIT
inline constexpr uint32_t MATERIAL_MAP_LAYER_VECS = (MATERIAL_MAP_UNITS + 3) / 4;  ///< The ivec4s MaterialUBO::mapLayers takes: a unit each.

/**
 * @brief std140 mirror of MaterialAsset: matches MaterialBlock in shaders/opengl/include/material.glsl field for field, in order.
 *
 * tests/render/opengl/blocks.cpp holds the two to one layout.
 */
struct MaterialUBO {
    glm::vec4 albedo{};            ///< rgb + opacity
    glm::vec4 emission{};          ///< rgb + emissiveStrength in w
    glm::vec4 sheenColor{};        ///< rgb + sheenRoughness in w
    glm::vec4 subsurfaceColor{};   ///< rgb, w unused
    glm::vec4 attenuationColor{};  ///< rgb + attenuationDistance in w
    glm::vec4 uvTransform{};       ///< uvScale in xy, uvOffset in zw

    float metallic           = 0.0f;
    float roughness          = 0.0f;
    float ior                = 0.0f;
    float ao                 = 0.0f;
    float normalScale        = 0.0f;
    float clearcoat          = 0.0f;
    float clearcoatRoughness = 0.0f;
    float subsurface         = 0.0f;
    float transmission       = 0.0f;
    float thicknessFactor    = 0.0f;
    float alphaCutoff        = 0.0f;
    int   type               = 0;     ///< MaterialType as int (the shader branches on Unlit / AlphaMask)
    int   textureFlags       = 0;     ///< Bit `1 << slot` set for each bound map (GLBindings::TextureSlots)
    float boxMapping         = 0.0f;  ///< MaterialAsset::boxMapping: meters a repeat, 0 for the mesh's UVs
    float pad0               = 0.0f;
    float pad1               = 0.0f;

    // A layered material's layers (MaterialAsset::layers); zero for any other.
    glm::vec4 layerTint[MaterialAsset::MAX_LAYERS]{};     ///< albedo factor; w the normal scale
    glm::vec4 layerTiling[MaterialAsset::MAX_LAYERS]{};   ///< xy the layer's repeats (MaterialAsset::layerTiling); zw unused
    glm::vec4 layerSurface[MaterialAsset::MAX_LAYERS]{};  ///< ao, roughness and metallic factors

    glm::ivec4 mapLayers[MATERIAL_MAP_LAYER_VECS]{};  ///< Each bound map's layer of its page, by unit: unit u in component u % 4 of vector u / 4.
};
static_assert(sizeof(MaterialUBO) == 352 + 16 * MATERIAL_MAP_LAYER_VECS, "MaterialUBO must match the std140 MaterialBlock layout");

/// The bytes from one block of a page to the next, rounded up so the next starts where any driver may bind it.
inline constexpr uint32_t MATERIAL_BLOCK_BYTES =
    (sizeof(MaterialUBO) + Vkm::OpenGL::MOST_OFFSET_ALIGNMENT - 1)
        / Vkm::OpenGL::MOST_OFFSET_ALIGNMENT * Vkm::OpenGL::MOST_OFFSET_ALIGNMENT;

/// The materials whose blocks a page holds.
inline constexpr uint32_t MATERIALS_PER_PAGE = BAND_BYTES / MATERIAL_BLOCK_BYTES;

/**
 * @brief GPU copy of a material: the PBR UBO and its texture handles, one to one with MaterialAsset.
 *
 * type() keeps the draw bucket readable without the ResourceManager.
 */
class GLMaterial {
    public:
        /// A texture handle bound to a sampler slot.
        struct TextureBinding {
            TextureHandle handle;
            uint32_t      slot = 0;
        };

        /**
         * @brief Uploads @p material, its block written through @p stream; follow() then takes its maps and layers.
         *
         * @param material The material.
         * @param stream   What its block is written through, every material's; outlives this.
         * @param page     The page its block lies in; outlives this.
         * @param at       The block's first byte there, a multiple of MATERIAL_BLOCK_BYTES no other material's lies at.
         */
        GLMaterial(
            const MaterialAsset& material,
            Vkm::OpenGL::StreamRing& stream,
            Vkm::OpenGL::Buffer& page,
            uint32_t at
        );
        ~GLMaterial();

        GLMaterial(const GLMaterial& other) = delete;
        GLMaterial& operator=(const GLMaterial& other) = delete;

        GLMaterial(GLMaterial && other) = delete;
        GLMaterial& operator=(GLMaterial && other) = delete;

    public:
        /// Uploads @p material again as it is now; follow() then takes its maps and layers.
        void update(const MaterialAsset& material);

        /**
         * @brief Takes the copies of its maps and layers as they are now: works out look() and cut() again, and a layered one's block takes each layer's factors.
         *
         * Call it after each upload of this material, of a map it binds or of a layer it blends, and after a fill of its layers' maps.
         *
         * @param mirror Holds the copies, this one among them.
         */
        void follow(const GLAssetMirror& mirror);

        void bind(uint32_t bindingPoint) const;

        /**
         * @brief Binds the page of every map this material references to its texture slot, and writes each map's layer into the block.
         *
         * A map not resolved yet binds the placeholder, so no slot keeps the last draw's texture.
         *
         * @param mirror Resolves the bindings' handles, and owns the placeholder.
         */
        void bindTextures(const GLAssetMirror& mirror) const;

        /**
         * @brief The map this material binds at @p slot, or an empty handle.
         *
         * @param slot One of GLBindings::TextureSlots.
         */
        TextureHandle mapAt(uint32_t slot) const;

        /**
         * @brief A number for everything it draws: its values, its maps' pixels, and a layered one's layers with theirs.
         *
         * @return The same number while none of those uploads again, and another once one does.
         */
        uint64_t look() const { return m_look; }

        /**
         * @brief A number for what cuts its shape: its type, its opacity, transmission and cutoff, how its UVs are laid, and the pixels of its albedo and transmission maps.
         *
         * @return Zero where it draws and casts as a solid (cutsItsShadow()).
         */
        uint64_t cut() const { return m_cut; }

        /// How it is drawn: MaterialAsset::type, but opaque where it blends layers.
        MaterialType type() const { return m_type; }

        /// Its block's values as uploaded: a decal reads its material's factors from them.
        const MaterialUBO& values() const { return m_data; }

        /**
         * @brief Whether it cuts its shadow: a cutout's at its cutoff, a transparent one's dithered by the light that its opacity and transmission let through (shaders/opengl/scene/shadow/masked).
         *
         * A transparent one that lets none through casts as a solid.
         */
        bool cutsItsShadow() const { return m_cut != 0; }

        /// Whether both faces draw: the passes leave culling off for its runs.
        bool doubleSided() const { return m_doubleSided; }

        /// Whether light passes through it: a transparent draw of it reads the scene behind it.
        bool refracts() const { return m_data.transmission > 0.0f; }

        /**
         * @brief Whether it uses none of the forward shader's optional features (subsurface, transmission, clearcoat, sheen), so it draws with the PLAIN program.
         *
         * Each must be off exactly, so this and the shader's own thresholds need not agree.
         */
        bool plain() const { return m_plain; }

        /// Whether it blends layers (MaterialAsset::layers), so it draws with the LAYERED program whatever plain() says.
        bool layered() const { return m_layerMaps != nullptr; }

        /// A layered one's layers (MaterialAsset::layers), as uploaded; all empty for any other.
        const std::array<MaterialHandle, MaterialAsset::MAX_LAYERS>& layers() const { return m_layers; }

        /// A layered one's layers' maps, which the mirror fills; null for any other.
        GLLayerMaps*       layerMaps()       { return m_layerMaps.get(); }
        const GLLayerMaps* layerMaps() const { return m_layerMaps.get(); }

        /// Samples a layered one's layers' maps at @p maxAnisotropy, as GLTexturePages::setAnisotropy does a page; nothing for another.
        void applyFiltering(float maxAnisotropy);

        const std::vector<TextureBinding>& textureBindings() const { return m_textureBindings; }

        /**
         * @brief Which upload this material's values came from, unique across every upload of every kind (newUploadId).
         *
         * It changes with each update().
         */
        uint64_t uploadId() const { return m_uploadId; }

    private:
        /// Lists the maps @p material, not layered, binds, and marks in its block which it has.
        void setMaps(const MaterialAsset& material);

        /// Lists the one map layered @p material binds itself and its layers' shares, and puts its layers' tiling into its block.
        void setLayers(const MaterialAsset& material);

        /// Puts each layer's factors from @p mirror's copy into the block, where a layer uploaded since they were last taken.
        void readLayers(const GLAssetMirror& mirror);

        /// What cut() answers with its maps' pixels as @p mirror has them.
        uint64_t cutWith(const GLAssetMirror& mirror) const;

        /// Writes m_data to its block through the stream: in the open region, or the next where it does not fit.
        void writeBlock() const;

    private:
        Vkm::OpenGL::StreamRing&     m_stream;                         ///< What its block is written through; the mirror's.
        Vkm::OpenGL::Buffer&         m_page;                           ///< The page its block lies in, written by the GPU alone; the mirror's.
        uint32_t                     m_at;                             ///< Its block's first byte there.
        mutable MaterialUBO          m_data{};                         ///< What its block holds; mutable, as bindTextures() writes each map's layer into it.
        std::array<MaterialHandle, MaterialAsset::MAX_LAYERS> m_layers{};  ///< See layers().
        std::unique_ptr<GLLayerMaps> m_layerMaps;                      ///< See layerMaps().
        uint64_t                     m_layersKey   = 0;                ///< A number for the uploads of this and its layers whose factors m_data holds.
        std::vector<TextureBinding>  m_textureBindings;
        MaterialType                 m_type        = MaterialType::Opaque;
        bool                         m_doubleSided = false;
        bool                         m_plain       = true;             ///< See plain().
        uint64_t                     m_uploadId    = 0;
        uint64_t                     m_look        = 0;                ///< See look().
        uint64_t                     m_cut         = 0;                ///< See cut().
};

} // namespace Vkm::Engine

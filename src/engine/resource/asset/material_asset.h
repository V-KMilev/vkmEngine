#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

#include "resource/resource.h"
#include "resource/asset_ref.h"
#include "resource/handle.h"

#include "resource/asset/texture_asset.h"

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

/**
 * @brief The list of a material's texture maps, as (serialized key, member, texture slot, how its image is read).
 *
 * Albedo's alpha is what AlphaMask cuts and Transparent blends on, and normals are in tangent space. metallicRoughness is packed as in glTF, roughness in green and metalness in blue, and aoMetallicRoughness adds occlusion in red. Each other Data map is read from its red channel.
 *
 * materialMapUse adds what the albedo and the two packed maps need beyond their TextureUsage.
 */
#define VKM_MATERIAL_MAPS(X)                                                          \
    X(albedo,              albedoTexture,              ALBEDO,                Color)  \
    X(normal,              normalTexture,              NORMAL,                Normal) \
    X(metallicRoughness,   metallicRoughnessTexture,   METALLIC_ROUGHNESS,    Data)   \
    X(metallic,            metallicTexture,            METALLIC,              Data)   \
    X(roughness,           roughnessTexture,           ROUGHNESS,             Data)   \
    X(ao,                  aoTexture,                  AO,                    Data)   \
    X(aoMetallicRoughness, aoMetallicRoughnessTexture, AO_METALLIC_ROUGHNESS, Data)   \
    X(emission,            emissionTexture,            EMISSION,              Color)  \
    X(clearcoat,           clearcoatTexture,           CLEARCOAT,             Data)   \
    X(transmission,        transmissionTexture,        TRANSMISSION,          Data)

/**
 * @brief How many maps the list has.
 *
 * A table of the maps that is written by hand asserts against it.
 */
#define VKM_MATERIAL_MAP_COUNT(key, member, slot, usage) +1
inline constexpr std::size_t MATERIAL_MAP_COUNT = 0 VKM_MATERIAL_MAPS(VKM_MATERIAL_MAP_COUNT);
#undef VKM_MATERIAL_MAP_COUNT

/**
 * @brief How the renderer draws a material: glTF's alpha modes, and Unlit, which draws albedo + emission without lighting.
 *
 * An AlphaMask surface drops the fragments whose alpha is below alphaCutoff.
 */
enum class MaterialType : uint8_t {
    Opaque,
    Transparent,
    Unlit,
    AlphaMask,
    Count
};

struct MaterialAsset;
using MaterialHandle = Handle<MaterialAsset>;

/**
 * @brief A material for physically based rendering (PBR), with glTF's parameters.
 *
 * A value multiplies its map where the material has one.
 */
struct MaterialAsset : public Resource {
    static constexpr uint32_t MAX_LAYERS = 4;  ///< The most materials that a layered material blends (layers).

    MaterialType type        = MaterialType::Opaque;
    float        alphaCutoff = 0.5f;
    bool         doubleSided = false;

    glm::vec4 albedo      = {1,1,1,1};
    float     metallic    = 0.0f;
    float     roughness   = 0.5f;
    float     ior         = 1.5f;
    float     ao          = 1.0f;
    float     normalScale = 1.0f;

    glm::vec3 emission         = {0,0,0};
    float     emissiveStrength = 1.0f;

    float clearcoat               = 0.0f;
    float clearcoatRoughness      = 0.0f;

    glm::vec3 sheenColor     = {0,0,0};
    float     sheenRoughness = 0.3f;

    float     subsurface      = 0.0f;
    glm::vec3 subsurfaceColor = {1,1,1};

    float transmission = 0.0f;
    // From glTF's KHR_materials_volume: the light that passes is pow(attenuationColor, path / attenuationDistance), where the path comes from thicknessFactor.
    float     thicknessFactor     = 0.0f;
    float     attenuationDistance = 1.0f;
    glm::vec3 attenuationColor    = {1,1,1};

    glm::vec2 uvScale  = {1.0f, 1.0f};
    glm::vec2 uvOffset = {0.0f, 0.0f};

    float boxMapping = 0.0f;

    float sway = 0.0f;

#define VKM_MATERIAL_MAP_MEMBER(key, member, slot, usage) AssetRef<TextureAsset> member;
    VKM_MATERIAL_MAPS(VKM_MATERIAL_MAP_MEMBER)
#undef VKM_MATERIAL_MAP_MEMBER

    std::array<MaterialHandle, MAX_LAYERS> layers{};      ///< Materials blended by the R, G, B and A of layerWeights, in place of this material's own maps and values, and always drawn opaque, whatever its type. Filled in by the engine and never saved.
    TextureHandle                          layerWeights;  ///< The share of each layer, read at the mesh's UVs.
    std::array<glm::vec2, MAX_LAYERS> layerTiling{};      ///< How often each layer repeats across the mesh's UVs, in place of the layer's own uvScale; 0 means once.

    /// Whether the material blends layers, as a terrain's ground does.
    bool layered() const {
        for (const MaterialHandle& layer : layers) {
            if (layer) return true;
        }
        return false;
    }
};

/// One of the maps of a material, such as `&MaterialAsset::albedoTexture`.
using MaterialMapMember = AssetRef<TextureAsset> MaterialAsset::*;

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::MaterialType, "Opaque", "Transparent", "Unlit", "AlphaMask")

// The fields that are not textures. Textures are saved apart, by name.
VKM_REFLECT_BEGIN(::Vkm::Engine::MaterialAsset)
    VKM_F(type, "Transparent blends by the albedo's alpha, AlphaMask cuts holes by it, and Unlit shows the color without any light on it")
    VKM_F(alphaCutoff, 0.0f, 1.0f, "Fragments with albedo alpha below it are dropped: foliage, leaves")
    VKM_F(doubleSided, "A back face draws too, lit as its own: cloth, leaves, single-plane cards")
    VKM_F(albedo, "Base color, and opacity in alpha, which a Transparent one blends by")
    VKM_F(metallic, 0.0f, 1.0f, "Metalness, 0 dielectric to 1 metal, multiplying its map")
    VKM_F(roughness, 0.0f, 1.0f, "Roughness, 0 smooth to 1 rough, multiplying its map")
    VKM_F(ior, 1.0f, 3.0f, "How strongly it reflects head-on: 1.0 air, 1.33 water, 1.5 glass, 2.4 diamond")
    VKM_F(ao, 0.0f, 1.0f, "Occlusion over the whole material, 0 occluded to 1 open: it dims indirect light, and direct at grazing angles")
    VKM_F(normalScale, 0.0f, 5.0f, "How far the normal map bends the surface: 0 flat, 1 as authored")
    VKM_F(emission, "Light the material gives off on its own")
    VKM_F(emissiveStrength, 0.0f, 64.0f, "HDR multiplier on the emission color; this is what drives bloom")
    VKM_F(clearcoat, 0.0f, 1.0f, "How much of a gloss layer lies over the base, dimming it: 0 none, 1 full")
    VKM_F(clearcoatRoughness, 0.0f, 1.0f, "Roughness of the coat alone; the layer under it keeps its own")
    VKM_F(sheenColor, "A soft sheen's tint, for cloth and velvet; black is none")
    VKM_F(sheenRoughness, 0.0f, 1.0f, "How far round from the rim the sheen spreads")
    VKM_F(subsurface, 0.0f, 1.0f, "How much light enters and leaves somewhere else: skin, wax, leaves")
    VKM_F(subsurfaceColor, "Color light picks up on its way back out")
    VKM_F(transmission, 0.0f, 1.0f, "How much light passes through instead of scattering off: 0 none, 1 glass. Only a Transparent material is seen through")
    VKM_F(thicknessFactor, 0.0f, 100.0f, "Volume thickness, meters; 0 is thin-walled, and neither bends nor absorbs light")
    VKM_F(attenuationDistance, 0.0001f, 1000.0f, "Meters in which white light turns the absorption color")
    VKM_F(attenuationColor, "What white light turns into over one absorption distance (white = clear)")
    VKM_F(uvScale, -10000.0f, 10000.0f, "Repeats of the maps across the UVs, per axis; the texture must wrap")
    VKM_F(uvOffset, -10000.0f, 10000.0f, "How far the maps slide, in repeats")
    VKM_F(boxMapping, 0.0f, 1000.0f, "Meters one repeat spans off the object's drawn box, counted from the world's origin where it never moves; 0 reads the UVs")
    VKM_F(sway, 0.0f, 2.0f, "How far the wind bends what stands on its own foot: 0 not at all, 0.04 a tree, 0.8 grass. Every part of one plant takes the same")
VKM_REFLECT_END()

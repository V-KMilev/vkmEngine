#pragma once

#include <iterator>

#include "resource/asset/material_asset.h"

namespace Vkm::Engine {

/// One texture slot of a material: its label, the member it edits and what it does.
struct MaterialMap {
    const char*       label;
    MaterialMapMember member;
    const char*       hint;
};

inline constexpr MaterialMap MATERIAL_MAPS[] = {
    {"Albedo",       &MaterialAsset::albedoTexture,              "Base color. Its alpha is what AlphaMask cuts and Transparent blends on"},
    {"Normal",       &MaterialAsset::normalTexture,              "Tangent-space normal map; the scale beside it sets how far it bends the surface"},
    {"Roughness",    &MaterialAsset::roughnessTexture,           "Roughness from the red channel, multiplied by the Roughness slider"},
    {"Metallic",     &MaterialAsset::metallicTexture,            "Metalness from the red channel, multiplied by the Metallic slider"},
    {"AO",           &MaterialAsset::aoTexture,                  "Ambient occlusion from the red channel; dims indirect light, and direct at grazing angles"},
    {"Emission",     &MaterialAsset::emissionTexture,            "Emissive color, multiplied by the Emission tint"},
    {"Metal+Rough",  &MaterialAsset::metallicRoughnessTexture,   "glTF packing: roughness in green, metallic in blue. Bound, it is used instead of the separate Roughness and Metallic maps"},
    {"AO+M+R",       &MaterialAsset::aoMetallicRoughnessTexture, "AO in red, roughness in green, metallic in blue. Bound, it is used instead of the three separate maps"},
    {"Clearcoat",    &MaterialAsset::clearcoatTexture,           "Clearcoat strength mask from the red channel; needs the Clearcoat feature"},
    {"Transmission", &MaterialAsset::transmissionTexture,        "Transmission mask from the red channel; needs the Transmission feature"},
};
static_assert(std::size(MATERIAL_MAPS) == MATERIAL_MAP_COUNT, "every material map needs a row");

} // namespace Vkm::Engine

#pragma once

#include "resource/asset/texture_asset.h"

namespace Vkm::Engine::Cook {

/**
 * @brief Make the cooked form of a texture: all of its mip levels, each one block-compressed where its content allows (docs/pipeline/inside.md, "The bake of a texture").
 *
 * A texture stays uncompressed when it is smaller than a block, is drawn with TextureFilterOverride::Nearest, has half floats, or when @p compress is false.
 *
 * @param source A decoded texture with one level and no gaps between its texels. One that is already compressed or has more levels is copied as it is.
 * @param out    Receives the cooked parameters and pixels. Its name is not changed.
 * @param roughnessNormal The decoded normal map that belongs to a metallic-roughness @p source; null when there is none.
 * @param compress Whether the levels may be block-compressed (ImportSettings::compress).
 * @return False when the number of pixels does not fit the parameters, or when a level could not be filtered. The content of @p out is then undefined.
 */
[[nodiscard]] bool bakeTexture(
    const TextureAsset& source,
    TextureAsset& out,
    const TextureAsset* roughnessNormal = nullptr,
    bool compress = true
);

} // namespace Vkm::Engine::Cook

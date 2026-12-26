#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "resource/resource.h"
#include "resource/handle.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

inline constexpr uint32_t MAX_TEXTURE_EDGE = 16384;  ///< The longest side a texture may have, in texels. Every render backend supports it or refuses to start.

/**
 * @brief What the alpha of a color image is used for, which decides how its mip levels are made.
 */
enum class TextureAlpha : uint8_t {
    Blended,  ///< Opacity, or not used. Each level is the plain average of the one above.
    CutOut,   ///< Compared with a cutoff (MaterialType::AlphaMask). Each level keeps the share of texels that pass.
    Count
};

/**
 * @brief How an image is read where it is used.
 *
 * An image file does not say it, and one image used in two ways is two textures (docs/resource/using.md, "How an image is read").
 */
struct TextureUse {
    TextureUsage usage = TextureUsage::Color;
    std::string  pairedNormal;                   ///< For a map that packs roughness in green, the name of the same material's normal map, whose detail the mip levels keep. Empty for none.
    TextureAlpha alpha = TextureAlpha::Blended;  ///< CutOut only for a color image that a material of type AlphaMask compares with its cutoff.

    bool operator==(const TextureUse& other) const {
        return usage == other.usage && pairedNormal == other.pairedNormal && alpha == other.alpha;
    }
    bool operator!=(const TextureUse& other) const { return !(*this == other); }

    /**
     * @brief The use as text: the usage's name, then `/CutOut` for a cut-out, then `+` and the name of the paired normal map.
     *
     * @return Such as "Color", "Color/CutOut" or "Data+<name>".
     */
    std::string spelled() const;

    /**
     * @brief Read a use from text, as spelled() writes it.
     *
     * @param text The text to read.
     * @param out  Receives the use. It is left as it was when @p text is not a use.
     * @return Whether @p text is a use.
     */
    static bool fromSpelling(const std::string& text, TextureUse& out);
};

/**
 * @brief An image as an asset: its pixels, and how the renderer stores and samples them.
 */
struct TextureAsset : public Resource {
    TextureParams        params;
    std::vector<uint8_t> pixelData    = {};                     ///< Every level that params.mipLevels counts, level 0 first, with no gaps: texels, or 4x4 blocks in a BC format. Empty once a host has freed them (docs/resource/using.md, "The kinds").
    std::string          pairedNormal = "";                     ///< Part of the texture's use (TextureUse::pairedNormal).
    TextureAlpha         alpha        = TextureAlpha::Blended;  ///< Part of the texture's use (TextureUse::alpha).
    bool                 loading      = false;                  ///< True while a worker decodes the texture.

    /**
     * @brief Whether the texture stores its color as sRGB.
     *
     * Known even while the texture is still being decoded.
     *
     * @return True for SRGB8, SRGBA8 and BC7SRGBA.
     */
    bool isSrgb() const { return isSrgbFormat(params.internalFormat); }

    /**
     * @brief What the texels mean, which the format tells.
     *
     * @return The usage that the texture was imported with.
     */
    TextureUsage usage() const { return textureUsageOf(params.internalFormat); }

    /// The use the texture was read for: usage(), pairedNormal and alpha.
    TextureUse use() const { return {usage(), pairedNormal, alpha}; }

    /// Set the parts of @p use that the format does not tell: the paired normal map and the alpha.
    void setUse(const TextureUse& use) {
        pairedNormal = use.pairedNormal;
        alpha        = use.alpha;
    }
};

/**
 * @brief Find why a texture cannot be uploaded: a side is longer than MAX_TEXTURE_EDGE, it has neither one level nor the whole chain down to 1x1, or its pixels are not exactly the bytes of those levels.
 *
 * The enum values are not checked.
 *
 * @param texture The texture to check, with its pixels loaded.
 * @return The first fault found, worded to follow "cannot be uploaded - ", or an empty string when there is none.
 */
std::string findTextureFault(const TextureAsset& texture);

/// findTextureFault() of a texture that has @p pixelBytes bytes of pixels, which need not be loaded.
std::string findTextureFault(const TextureParams& params, uint64_t pixelBytes);

using TextureHandle = Handle<TextureAsset>;

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::TextureAlpha, "Blended", "CutOut")

#pragma once

#include <algorithm>
#include <cstdint>

#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

// A cooked texture holds the values of these enums, so changing a number needs a new COOKER_VERSION. They start at 0 and have no gaps, so that any byte below Count is a valid value.

/**
 * @brief How a texture's texels are stored: as channels of one byte or one half float each, linear or sRGB, or as compressed blocks of 4x4 texels.
 *
 * Only the cook makes the compressed ones, the BC formats.
 */
enum class TextureInternalFormat : uint8_t {
    R8       = 0,
    RG8      = 1,
    RGB8     = 2,
    RGBA8    = 3,
    SRGB8    = 4,
    SRGBA8   = 5,
    R16F     = 6,   ///< One linear channel, a half float.
    RG16F    = 7,   ///< Two linear channels, half floats.
    RGBA16F  = 8,   ///< Linear RGBA, half floats, for light brighter than 1.
    BC4R     = 9,   ///< One linear channel, 8 bytes a block (RGTC1).
    BC5RG    = 10,  ///< Two linear channels, 16 bytes a block (RGTC2).
    BC7RGBA  = 11,  ///< Linear RGBA, 16 bytes a block (BPTC).
    BC7SRGBA = 12,  ///< sRGB color with linear alpha, 16 bytes a block (BPTC).

    Count
};

/**
 * @brief What a sampler returns for UVs outside [0,1].
 */
enum class TextureWrapMode : uint8_t {
    Repeat         = 0,
    MirroredRepeat = 1,
    ClampToEdge    = 2,
    ClampToBorder  = 3,

    Count
};

/**
 * @brief A filter for one texture, in place of the trilinear filter that all others use.
 *
 * Nearest is for images that must not be blended, such as pixel art.
 */
enum class TextureFilterOverride : uint8_t {
    None    = 0,
    Nearest = 1,

    Count
};

/**
 * @brief How a texture is stored and sampled.
 */
struct TextureParams {
    uint32_t width  = 0;
    uint32_t height = 0;

    TextureInternalFormat internalFormat = TextureInternalFormat::RGBA8;

    TextureWrapMode wrapS = TextureWrapMode::ClampToEdge;
    TextureWrapMode wrapT = TextureWrapMode::ClampToEdge;

    TextureFilterOverride filterOverride = TextureFilterOverride::None;

    bool generateMipmaps = true;

    uint32_t mipLevels = 1;  ///< How many levels the pixel data holds, level 0 first: one, or the whole chain down to 1x1.
};

/**
 * @brief What a texture's texels mean, which decides how the image is decoded, stored, mipmapped and compressed.
 */
enum class TextureUsage : uint8_t {
    Color,   ///< An sRGB color, such as albedo or emission. Its mip levels are averaged as light and weighted by alpha.
    Data,    ///< Linear values, such as roughness, a mask or a packed map. Each channel is filtered on its own.
    Normal,  ///< A tangent-space normal. Only x and y are stored, and the shader works out z.
    Table,   ///< Values that are looked up texel by texel, such as a color grade. Three bytes a texel, with no mip levels and never compressed.
    Count
};

/**
 * @brief How many channels are stored for an image file.
 *
 * Gray with alpha becomes four, as a two-channel format would give a shader no alpha, and gray color too, as no sRGB format has one channel. Data of three channels becomes four, as RGB8 is a table's.
 *
 * @param fileChannels How many channels the file has, as the decoder says.
 * @param usage        What the texels mean.
 * @return The number of channels to store, for inferInternalFormat(); 2 for a normal and 3 for a table.
 */
inline int decodeChannels(int fileChannels, TextureUsage usage) {
    if (usage == TextureUsage::Normal) return 2;
    if (usage == TextureUsage::Table) return 3;
    // The one other count that a format of the usage has.
    const int narrow = usage == TextureUsage::Color ? 3 : 1;
    return fileChannels == narrow ? narrow : 4;
}

/**
 * @brief The storage format for a number of channels and a usage, with one byte a channel.
 *
 * No two usages share a format, so textureUsageOf() can tell the usage from it.
 *
 * @param channels The channels stored for each texel, from decodeChannels(). An unexpected count gives the usage's widest format.
 * @param usage    What the texels mean.
 * @return The storage format.
 */
inline TextureInternalFormat inferInternalFormat(int channels, TextureUsage usage) {
    if (usage == TextureUsage::Color) {
        return (channels == 3) ? TextureInternalFormat::SRGB8 : TextureInternalFormat::SRGBA8;
    }
    if (usage == TextureUsage::Normal) return TextureInternalFormat::RG8;
    if (usage == TextureUsage::Table) return TextureInternalFormat::RGB8;
    return (channels == 1) ? TextureInternalFormat::R8 : TextureInternalFormat::RGBA8;
}

/**
 * @brief The half-float format for a data file with more than a byte a channel.
 *
 * There is none with three channels here.
 *
 * @param fileChannels How many channels the file has, as the decoder says.
 * @return R16F for gray, RGBA16F for the rest.
 */
inline TextureInternalFormat halfFloatFormatOf(int fileChannels) {
    return fileChannels == 1 ? TextureInternalFormat::R16F : TextureInternalFormat::RGBA16F;
}

/**
 * @brief Whether a format stores its color as sRGB.
 *
 * @param format The storage format.
 * @return True for SRGB8, SRGBA8 and BC7SRGBA.
 */
inline bool isSrgbFormat(TextureInternalFormat format) {
    return format == TextureInternalFormat::SRGB8 || format == TextureInternalFormat::SRGBA8
        || format == TextureInternalFormat::BC7SRGBA;
}

/**
 * @brief What the texels of a texture in a format mean.
 *
 * It is the inverse of inferInternalFormat(), and covers the BC formats too.
 *
 * @param format The storage format.
 * @return Color for the sRGB formats, Normal for RG8 and BC5, Table for RGB8, Data otherwise.
 */
inline TextureUsage textureUsageOf(TextureInternalFormat format) {
    if (isSrgbFormat(format)) return TextureUsage::Color;
    if (format == TextureInternalFormat::RG8 || format == TextureInternalFormat::BC5RG) {
        return TextureUsage::Normal;
    }
    if (format == TextureInternalFormat::RGB8) return TextureUsage::Table;
    return TextureUsage::Data;
}

/**
 * @brief The bytes of one 4x4 block.
 *
 * @param format The storage format.
 * @return 8 for BC4, 16 for BC5 and BC7, 0 for a format that is not compressed.
 */
inline uint64_t blockBytes(TextureInternalFormat format) {
    switch (format) {
        case TextureInternalFormat::BC4R:     return 8;
        case TextureInternalFormat::BC5RG:
        case TextureInternalFormat::BC7RGBA:
        case TextureInternalFormat::BC7SRGBA: return 16;
        case TextureInternalFormat::R8:
        case TextureInternalFormat::RG8:
        case TextureInternalFormat::RGB8:
        case TextureInternalFormat::RGBA8:
        case TextureInternalFormat::SRGB8:
        case TextureInternalFormat::SRGBA8:
        case TextureInternalFormat::R16F:
        case TextureInternalFormat::RG16F:
        case TextureInternalFormat::RGBA16F:
        case TextureInternalFormat::Count:    return 0;
    }
    return 0;
}

/**
 * @brief Whether a format stores blocks of 4x4 texels.
 *
 * @param format The storage format.
 * @return True for the BC formats.
 */
inline bool isCompressedFormat(TextureInternalFormat format) {
    return blockBytes(format) != 0;
}

/**
 * @brief How many channels a texel has.
 *
 * For a compressed format, these are the channels its blocks decode to.
 *
 * @param format The storage format. Count gives 4.
 * @return 1 to 4.
 */
inline uint32_t channelsOf(TextureInternalFormat format) {
    switch (format) {
        case TextureInternalFormat::R8:
        case TextureInternalFormat::R16F:
        case TextureInternalFormat::BC4R:     return 1;
        case TextureInternalFormat::RG8:
        case TextureInternalFormat::RG16F:
        case TextureInternalFormat::BC5RG:    return 2;
        case TextureInternalFormat::RGB8:
        case TextureInternalFormat::SRGB8:    return 3;
        case TextureInternalFormat::RGBA8:
        case TextureInternalFormat::SRGBA8:
        case TextureInternalFormat::RGBA16F:
        case TextureInternalFormat::BC7RGBA:
        case TextureInternalFormat::BC7SRGBA:
        case TextureInternalFormat::Count:    break;
    }
    return 4;
}

/**
 * @brief Whether each channel is a half float and not a byte.
 *
 * @param format The storage format. A compressed one decodes to bytes.
 * @return True for R16F, RG16F and RGBA16F.
 */
inline bool isHalfFloatFormat(TextureInternalFormat format) {
    return format == TextureInternalFormat::R16F || format == TextureInternalFormat::RG16F
        || format == TextureInternalFormat::RGBA16F;
}

/**
 * @brief The bytes of one texel.
 *
 * @param format The storage format, which must not be a BC one.
 * @return 1 to 8.
 */
inline uint64_t texelBytes(TextureInternalFormat format) {
    return channelsOf(format) * (isHalfFloatFormat(format) ? 2u : 1u);
}

/**
 * @brief How many levels the full mip chain of an image has.
 *
 * @param width  The width of level 0.
 * @param height The height of level 0.
 * @return The count, level 0 included; 0 for an empty image.
 */
constexpr uint32_t mipChainLength(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) return 0;
    uint32_t extent = std::max(width, height);
    uint32_t levels = 1;
    while (extent > 1) {
        extent >>= 1;
        ++levels;
    }
    return levels;
}

/**
 * @brief One side of a mip level, from the same side of level 0.
 *
 * @param extent The width or the height of level 0.
 * @param level  The mip level; 0 is the image itself.
 * @return The side at that level, at least 1.
 */
constexpr uint32_t mipExtent(uint32_t extent, uint32_t level) {
    return (level >= 32) ? 1u : std::max(extent >> level, 1u);
}

/**
 * @brief The bytes of one unit of the texture's data: a block in a BC format, or else a texel.
 *
 * @param params The texture's description.
 * @return blockBytes() for a BC format, texelBytes() otherwise.
 */
inline uint64_t textureUnitBytes(const TextureParams& params) {
    return isCompressedFormat(params.internalFormat)
        ? blockBytes(params.internalFormat)
        : texelBytes(params.internalFormat);
}

/**
 * @brief How many units (textureUnitBytes) a mip level has.
 *
 * In a BC format, a side that is not a multiple of 4 is rounded up to one.
 *
 * @param params The texture's description.
 * @param level  The mip level; 0 is the image itself.
 * @return Blocks for a BC format, texels otherwise. It cannot overflow, whatever the sides.
 */
inline uint64_t textureLevelUnits(const TextureParams& params, uint32_t level) {
    const uint64_t width  = mipExtent(params.width, level);
    const uint64_t height = mipExtent(params.height, level);
    if (!isCompressedFormat(params.internalFormat)) return width * height;
    return ((width + 3) / 4) * ((height + 3) / 4);
}

/**
 * @brief The bytes of a mip level.
 *
 * The product can overflow for sides that were not checked (findTextureFault).
 *
 * @param params The texture's description.
 * @param level  The mip level; 0 is the image itself.
 * @return The level's byte count.
 */
inline uint64_t textureLevelBytes(const TextureParams& params, uint32_t level) {
    return textureLevelUnits(params, level) * textureUnitBytes(params);
}

/**
 * @brief Whether the renderer makes the mip levels from level 0 when it uploads the texture.
 *
 * Never for a BC format, as a GPU cannot make its levels.
 *
 * @param params The texture's description.
 * @return True when generateMipmaps is set, only level 0 is there and the format is not a BC one.
 */
inline bool buildsMipsAtUpload(const TextureParams& params) {
    return params.generateMipmaps && params.mipLevels == 1 && !isCompressedFormat(params.internalFormat);
}

/**
 * @brief Whether the texture has mip levels when it is sampled, either stored or made at upload.
 *
 * With a mipmap filter over level 0 alone, it would read as black.
 *
 * @param params The texture's description.
 * @return True when there are levels below level 0.
 */
inline bool isMipmapped(const TextureParams& params) {
    return params.mipLevels > 1 || buildsMipsAtUpload(params);
}

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::TextureUsage, "Color", "Data", "Normal", "Table")

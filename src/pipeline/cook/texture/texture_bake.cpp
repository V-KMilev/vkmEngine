#define VKM_LOG_CATEGORY "COOK"

#include "cook/texture/texture_bake.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <vector>

#include <basisu_bc7e_scalar.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/packing.hpp>
#include <stb_image_resize2.h>

#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "cook/texture/bc4_encoder.h"
#include "portable_math.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine::Cook {

namespace {

std::optional<TextureInternalFormat> blockFormatOf(TextureInternalFormat format) {
    switch (format) {
        case TextureInternalFormat::R8:       return TextureInternalFormat::BC4R;
        case TextureInternalFormat::RG8:      return TextureInternalFormat::BC5RG;
        case TextureInternalFormat::SRGB8:
        case TextureInternalFormat::SRGBA8:   return TextureInternalFormat::BC7SRGBA;
        case TextureInternalFormat::RGB8:
        case TextureInternalFormat::RGBA8:    return TextureInternalFormat::BC7RGBA;
        case TextureInternalFormat::R16F:
        case TextureInternalFormat::RG16F:
        case TextureInternalFormat::RGBA16F:
        case TextureInternalFormat::BC4R:
        case TextureInternalFormat::BC5RG:
        case TextureInternalFormat::BC7RGBA:
        case TextureInternalFormat::BC7SRGBA:
        case TextureInternalFormat::Count:    break;
    }
    return std::nullopt;
}

// Only an sRGB color is weighted by its alpha. A linear texture with four channels is a packed mask.
stbir_pixel_layout filterLayoutOf(uint32_t channels, bool srgb) {
    switch (channels) {
        case 1:  return STBIR_1CHANNEL;
        case 2:  return STBIR_2CHANNEL;
        case 3:  return STBIR_RGB;
        default: return srgb ? STBIR_RGBA : STBIR_4CHANNEL;
    }
}

// A filter with negative weights would make dark rings around light that is far brighter than 1.
stbir_filter filterOf(TextureInternalFormat format) {
    return isHalfFloatFormat(format) ? STBIR_FILTER_BOX : STBIR_FILTER_DEFAULT;
}

stbir_edge edgeOf(TextureWrapMode wrap) {
    switch (wrap) {
        case TextureWrapMode::Repeat:         return STBIR_EDGE_WRAP;
        case TextureWrapMode::MirroredRepeat: return STBIR_EDGE_REFLECT;
        case TextureWrapMode::ClampToEdge:    return STBIR_EDGE_CLAMP;
        case TextureWrapMode::ClampToBorder:  return STBIR_EDGE_ZERO;
        case TextureWrapMode::Count:          break;
    }
    return STBIR_EDGE_CLAMP;
}

// bc7e fills its read-only tables once, and no encoding may run at that time.
void initEncoders() {
    static std::once_flag s_once;
    std::call_once(s_once, [] { bc7e_scalar::bc7e_compress_block_init(); });
}

using Bc7Params = bc7e_scalar::bc7e_compress_block_params;

Bc7Params bc7Params(bool srgb) {
    Bc7Params params;
    // The weights for how the eye sees color are wrong for a normal or a mask.
    bc7e_scalar::bc7e_compress_block_params_init_basic(&params, srgb);
    return params;
}

struct LevelTexels {
    const uint8_t* texels   = nullptr;
    uint32_t       width    = 0;
    uint32_t       height   = 0;
    uint32_t       channels = 0;
};

std::vector<uint32_t> blockRow(const LevelTexels& level, uint32_t blockY) {
    const uint32_t blocksWide = (level.width + 3) / 4;
    std::vector<uint32_t> row(static_cast<size_t>(blocksWide) * 16);
    for (uint32_t blockX = 0; blockX < blocksWide; ++blockX) {
        for (uint32_t y = 0; y < 4; ++y) {
            const uint32_t line = std::min(blockY * 4 + y, level.height - 1);
            for (uint32_t x = 0; x < 4; ++x) {
                const uint32_t column = std::min(blockX * 4 + x, level.width - 1);
                const size_t at = (static_cast<size_t>(line) * level.width + column) * level.channels;
                const uint8_t* texel = level.texels + at;
                uint8_t* pixel = reinterpret_cast<uint8_t*>(&row[blockX * 16 + y * 4 + x]);
                pixel[0] = texel[0];
                pixel[1] = level.channels > 1 ? texel[1] : 0;
                pixel[2] = level.channels > 2 ? texel[2] : 0;
                pixel[3] = level.channels > 3 ? texel[3] : 255;
            }
        }
    }
    return row;
}

// Mode 6 takes 254 for a block's full alpha where that fits its color better, and what is behind a blended surface shines through. The lowest bit of its two ends makes the alpha whole, and moves the color by 1 of 255 at most.
void setOpaque(const uint32_t* texels, uint64_t* block) {
    constexpr uint64_t MODE_BITS = 0x7F;
    constexpr uint64_t MODE_6    = 0x40;
    if ((block[0] & MODE_BITS) != MODE_6) return;
    if (!std::all_of(texels, texels + 16, [](uint32_t texel) { return texel >> 24 == 255; })) return;
    block[0] |= uint64_t{1} << 63;
    block[1] |= 1;
}

void encodeBlocks(
    const std::vector<uint32_t>& row,
    TextureInternalFormat blockFormat,
    const Bc7Params& bc7,
    uint8_t* out
) {
    const auto blocks = static_cast<uint32_t>(row.size() / 16);
    if (blockFormat != TextureInternalFormat::BC4R && blockFormat != TextureInternalFormat::BC5RG) {
        auto* encoded = reinterpret_cast<uint64_t*>(out);
        bc7e_scalar::bc7e_compress_blocks(blocks, encoded, row.data(), &bc7);
        for (uint32_t blockX = 0; blockX < blocks; ++blockX) setOpaque(&row[blockX * 16], encoded + blockX * 2);
        return;
    }
    const uint32_t used  = blockFormat == TextureInternalFormat::BC4R ? 1 : 2;
    const uint64_t bytes = blockBytes(blockFormat);
    uint8_t channels[16 * 2];
    for (uint32_t blockX = 0; blockX < blocks; ++blockX) {
        const uint8_t* rgba = reinterpret_cast<const uint8_t*>(&row[blockX * 16]);
        for (uint32_t i = 0; i < 16; ++i) {
            for (uint32_t c = 0; c < used; ++c) channels[i * used + c] = rgba[i * 4 + c];
        }
        uint8_t* block = out + blockX * bytes;
        if (used == 1) encodeBC4Block(channels, block);
        else           encodeBC5Block(channels, block);
    }
}

void encodeLevel(
    const LevelTexels& level,
    TextureInternalFormat blockFormat,
    const Bc7Params& bc7,
    uint8_t* out
) {
    const uint32_t blocksHigh = (level.height + 3) / 4;
    const uint64_t rowBytes   = static_cast<uint64_t>((level.width + 3) / 4) * blockBytes(blockFormat);
    Platform::parallelFor(blocksHigh, 1, [&](size_t blockY) {
        const std::vector<uint32_t> row = blockRow(level, static_cast<uint32_t>(blockY));
        encodeBlocks(row, blockFormat, bc7, out + blockY * rowBytes);
    });
}

enum class Filtering {
    Color,  ///< An sRGB color, filtered as linear light and weighted by its alpha.
    Data,   ///< Numbers, with each channel filtered on its own.
    Normal  ///< A direction: z is computed from x and y before the filter, and the result is made a unit vector.
};

// A material can change its cutoff at any time, so the cook takes the default.
float alphaCutoff() {
    return MaterialAsset{}.alphaCutoff;
}

struct Coverage {
    size_t standing = 0;  ///< Texels that the cutoff does not drop.
    size_t texels   = 0;
};

Coverage coverageOf(const std::vector<float>& rgba) {
    const float cutoff = alphaCutoff();
    Coverage coverage{0, rgba.size() / 4};
    for (size_t i = 3; i < rgba.size(); i += 4) coverage.standing += rgba[i] >= cutoff;
    return coverage;
}

// The scale of a level's alpha that leaves at least the full texture's share of its texels standing (Castano).
float coverageScale(const std::vector<float>& rgba, const Coverage& full) {
    std::vector<float> alphas;
    for (size_t i = 3; i < rgba.size(); i += 4) {
        if (rgba[i] > 0.0f) alphas.push_back(rgba[i]);
    }
    const Coverage level = coverageOf(rgba);
    const size_t wanted  = std::min((full.standing * level.texels + full.texels - 1) / full.texels, alphas.size());
    if (wanted == 0 || wanted == level.standing) return 1.0f;

    const auto last = alphas.begin() + static_cast<std::ptrdiff_t>(wanted - 1);
    std::nth_element(alphas.begin(), last, alphas.end(), std::greater<>());
    // One step up, so that the rounding of the division cannot leave the last one under the cutoff.
    return std::nextafter(alphaCutoff() / *last, std::numeric_limits<float>::max());
}

// With PortableMath::root, because the C library's pow can differ in the last bit between platforms.
float decodeSrgb(double encoded) {
    if (encoded <= 0.04045) return static_cast<float>(encoded / 12.92);
    const double x       = (encoded + 0.055) / 1.055;
    const double squared = x * x;
    return static_cast<float>(squared * PortableMath::root(squared, 5));  // x^2.4
}

float srgbToLinear(uint8_t value) {
    static const std::array<float, 256> s_table = [] {
        std::array<float, 256> table{};
        for (size_t i = 0; i < table.size(); ++i) table[i] = decodeSrgb(static_cast<double>(i) / 255.0);
        return table;
    }();
    return s_table[value];
}

uint8_t quantize(float value) {
    return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}

// Compares with the decoded points halfway between two bytes, so it is the exact inverse of the decoding.
uint8_t linearToSrgb(float value) {
    static const std::array<float, 255> s_midpoints = [] {
        std::array<float, 255> midpoints{};
        for (size_t i = 0; i < midpoints.size(); ++i) {
            midpoints[i] = decodeSrgb((static_cast<double>(i) + 0.5) / 255.0);
        }
        return midpoints;
    }();
    const auto reached = std::upper_bound(s_midpoints.begin(), s_midpoints.end(), value);
    return static_cast<uint8_t>(reached - s_midpoints.begin());
}

// A normal gets its z here, because directions can only be averaged with all three.
std::vector<float> toLinear(
    const std::vector<uint8_t>& texels,
    TextureInternalFormat format,
    Filtering filtering
) {
    if (isHalfFloatFormat(format)) {
        std::vector<float> out(texels.size() / sizeof(uint16_t));
        for (size_t i = 0; i < out.size(); ++i) {
            uint16_t half = 0;
            std::memcpy(&half, &texels[i * sizeof(uint16_t)], sizeof(uint16_t));
            out[i] = glm::unpackHalf1x16(half);
        }
        return out;
    }
    const uint32_t channels = channelsOf(format);
    if (filtering == Filtering::Normal) {
        const size_t count = texels.size() / 2;
        std::vector<float> xyz(count * 3);
        for (size_t i = 0; i < count; ++i) {
            const float x = texels[i * 2 + 0] / 255.0f * 2.0f - 1.0f;
            const float y = texels[i * 2 + 1] / 255.0f * 2.0f - 1.0f;
            xyz[i * 3 + 0] = x;
            xyz[i * 3 + 1] = y;
            xyz[i * 3 + 2] = std::sqrt(std::max(0.0f, 1.0f - x * x - y * y));
        }
        return xyz;
    }

    std::vector<float> out(texels.size());
    for (size_t i = 0; i < texels.size(); ++i) {
        // Alpha is never sRGB.
        const bool color = filtering == Filtering::Color && (channels < 4 || i % 4 != 3);
        out[i] = color ? srgbToLinear(texels[i]) : texels[i] / 255.0f;
    }
    return out;
}

// A filtered normal is shorter than 1 where the directions differ. Stored as it is, its x and y would give a wrong z.
void renormalize(std::vector<float>& xyz) {
    for (size_t i = 0; i + 2 < xyz.size(); i += 3) {
        const glm::vec3 n(xyz[i], xyz[i + 1], xyz[i + 2]);
        const float length   = glm::length(n);
        const glm::vec3 unit = length > glm::epsilon<float>() ? n / length : glm::vec3(0.0f, 0.0f, 1.0f);
        xyz[i + 0] = unit.x;
        xyz[i + 1] = unit.y;
        xyz[i + 2] = unit.z;
    }
}

std::vector<uint8_t> toStored(
    const std::vector<float>& linear,
    TextureInternalFormat format,
    Filtering filtering,
    float alphaScale
) {
    if (isHalfFloatFormat(format)) {
        std::vector<uint8_t> out(linear.size() * sizeof(uint16_t));
        for (size_t i = 0; i < linear.size(); ++i) {
            const uint16_t half = glm::packHalf1x16(linear[i]);
            std::memcpy(&out[i * sizeof(uint16_t)], &half, sizeof(uint16_t));
        }
        return out;
    }
    const uint32_t channels = channelsOf(format);
    if (filtering == Filtering::Normal) {
        const size_t count = linear.size() / 3;
        std::vector<uint8_t> xy(count * 2);
        for (size_t i = 0; i < count; ++i) {
            xy[i * 2 + 0] = quantize(linear[i * 3 + 0] * 0.5f + 0.5f);
            xy[i * 2 + 1] = quantize(linear[i * 3 + 1] * 0.5f + 0.5f);
        }
        return xy;
    }

    std::vector<uint8_t> out(linear.size());
    for (size_t i = 0; i < linear.size(); ++i) {
        const bool alpha = channels == 4 && i % 4 == 3;
        if (alpha)                              out[i] = quantize(linear[i] * alphaScale);
        else if (filtering == Filtering::Color) out[i] = linearToSrgb(linear[i]);
        else                                    out[i] = quantize(linear[i]);
    }
    return out;
}

// The normal map's levels, as averages that are not made unit vectors again. The more the directions differ, the shorter the average.
struct NormalPyramid {
    struct Level {
        int                    width  = 0;
        int                    height = 0;
        std::vector<glm::vec3> mean;
    };
    std::vector<Level> levels;
};

NormalPyramid buildNormalPyramid(const TextureAsset& normal) {
    NormalPyramid pyramid;
    const TextureParams& params = normal.params;
    if (channelsOf(params.internalFormat) != 2
        || normal.pixelData.size() != static_cast<size_t>(params.width) * params.height * 2) {
        return pyramid;
    }
    NormalPyramid::Level top;
    top.width  = static_cast<int>(params.width);
    top.height = static_cast<int>(params.height);
    top.mean.resize(static_cast<size_t>(top.width) * top.height);
    for (size_t i = 0; i < top.mean.size(); ++i) {
        const float x = normal.pixelData[i * 2 + 0] / 255.0f * 2.0f - 1.0f;
        const float y = normal.pixelData[i * 2 + 1] / 255.0f * 2.0f - 1.0f;
        top.mean[i] = glm::vec3(x, y, std::sqrt(std::max(0.0f, 1.0f - x * x - y * y)));
    }
    pyramid.levels.push_back(std::move(top));
    while (pyramid.levels.back().width > 1 || pyramid.levels.back().height > 1) {
        const NormalPyramid::Level& above = pyramid.levels.back();
        NormalPyramid::Level below;
        below.width  = std::max(above.width / 2, 1);
        below.height = std::max(above.height / 2, 1);
        below.mean.resize(static_cast<size_t>(below.width) * below.height);
        for (int y = 0; y < below.height; ++y) {
            for (int x = 0; x < below.width; ++x) {
                glm::vec3 sum(0.0f);
                for (int dy = 0; dy < 2; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        const int sx = std::min(x * 2 + dx, above.width - 1);
                        const int sy = std::min(y * 2 + dy, above.height - 1);
                        sum += above.mean[static_cast<size_t>(sy) * above.width + sx];
                    }
                }
                below.mean[static_cast<size_t>(y) * below.width + x] = sum * 0.25f;
            }
        }
        pyramid.levels.push_back(std::move(below));
    }
    return pyramid;
}

// Toksvig's idea in the von Mises-Fisher form (Neubelt and Pettineo): an average normal of length l stands for a spread of kappa = (3l - l^3) / (1 - l^2), and a GGX lobe that is widened by it has alpha^2 + 2 / kappa.
void foldNormalVariance(
    std::vector<float>& level,
    int width,
    int height,
    uint32_t channels,
    const NormalPyramid& pyramid
) {
    if (pyramid.levels.empty() || channels < 2) return;
    const NormalPyramid::Level& top = pyramid.levels.front();
    // How many texels of the full normal map lie along one texel of this level.
    const float span = std::max(static_cast<float>(top.width) / static_cast<float>(width), 1.0f);
    const int   last = static_cast<int>(pyramid.levels.size()) - 1;
    // The whole number nearest to log2(span), up to last: 2^(pick - 1/2) <= span < 2^(pick + 1/2). Squared, the test is exact, unlike the C library's log2.
    const double spanSquared = static_cast<double>(span) * static_cast<double>(span);
    int pick = 0;
    while (pick < last && spanSquared >= std::ldexp(1.0, 2 * pick + 1)) ++pick;
    if (pick <= 0) return;
    const NormalPyramid::Level& source = pyramid.levels[static_cast<size_t>(pick)];
    for (int y = 0; y < height; ++y) {
        const int sy = std::min(y * source.height / std::max(height, 1), source.height - 1);
        for (int x = 0; x < width; ++x) {
            const int sx = std::min(x * source.width / std::max(width, 1), source.width - 1);
            const glm::vec3 mean = source.mean[static_cast<size_t>(sy) * source.width + sx];
            // 2 / kappa, written so that it is zero when all normals agree.
            const float l        = glm::clamp(glm::length(mean), glm::epsilon<float>(), 1.0f);
            const float variance = 2.0f * (1.0f - l * l) / (l * (3.0f - l * l));
            float& rough = level[(static_cast<size_t>(y) * width + x) * channels + 1];
            const float alpha = rough * rough;
            rough = std::min(std::sqrt(std::sqrt(alpha * alpha + variance)), 1.0f);
        }
    }
}

bool filterChain(
    const TextureAsset& source,
    Filtering filtering,
    const NormalPyramid& pyramid,
    std::vector<std::vector<uint8_t>>& chain
) {
    const TextureParams& params = source.params;
    const TextureInternalFormat format = params.internalFormat;
    const uint32_t channels = channelsOf(format);
    const uint32_t levels   = static_cast<uint32_t>(chain.size());
    const uint32_t filtered = filtering == Filtering::Normal ? 3 : channels;
    // Only a cut-out keeps its coverage. Any other alpha is averaged, so the opaque parts of a blended image stay opaque.
    const bool cutOut = filtering == Filtering::Color && channels == 4
        && source.alpha == TextureAlpha::CutOut;

    chain[0] = source.pixelData;
    if (!pyramid.levels.empty()) {
        std::vector<float> top = toLinear(source.pixelData, format, filtering);
        const int topWidth     = static_cast<int>(params.width);
        const int topHeight    = static_cast<int>(params.height);
        foldNormalVariance(top, topWidth, topHeight, channels, pyramid);
        chain[0] = toStored(top, format, filtering, 1.0f);
    }

    std::vector<float> above = levels > 1
        ? toLinear(source.pixelData, format, filtering)
        : std::vector<float>{};
    const Coverage full = cutOut ? coverageOf(above) : Coverage{};
    for (uint32_t level = 1; level < levels; ++level) {
        const int width      = static_cast<int>(mipExtent(params.width, level));
        const int height     = static_cast<int>(mipExtent(params.height, level));
        const int fromWidth  = static_cast<int>(mipExtent(params.width, level - 1));
        const int fromHeight = static_cast<int>(mipExtent(params.height, level - 1));
        std::vector<float> below(static_cast<size_t>(width) * height * filtered);
        const bool resized = stbir_resize(
            above.data(),
            fromWidth,
            fromHeight,
            0,
            below.data(),
            width,
            height,
            0,
            filterLayoutOf(filtered, isSrgbFormat(format)),
            STBIR_TYPE_FLOAT,
            edgeOf(params.wrapS),
            filterOf(format)
        );
        if (!resized) {
            LOG_ERROR("Texture '%s': mip level %u could not be filtered", source.name().c_str(), level);
            return false;
        }
        if (filtering == Filtering::Normal) renormalize(below);
        const float alphaScale = cutOut ? coverageScale(below, full) : 1.0f;
        if (pyramid.levels.empty()) {
            chain[level] = toStored(below, format, filtering, alphaScale);
        } else {
            std::vector<float> folded = below;
            foldNormalVariance(folded, width, height, channels, pyramid);
            chain[level] = toStored(folded, format, filtering, alphaScale);
        }
        above = std::move(below);
    }
    return true;
}

void storeChain(
    const TextureAsset& source,
    const std::vector<std::vector<uint8_t>>& chain,
    bool compress,
    TextureAsset& out
) {
    const TextureParams& params = source.params;
    const uint32_t levels = static_cast<uint32_t>(chain.size());
    out.params           = params;
    out.params.mipLevels = levels;

    const std::optional<TextureInternalFormat> block = blockFormatOf(params.internalFormat);
    compress = compress && block && params.width >= 4 && params.height >= 4
        && params.filterOverride != TextureFilterOverride::Nearest;
    if (compress) out.params.internalFormat = *block;

    uint64_t total = 0;
    for (uint32_t level = 0; level < levels; ++level) total += textureLevelBytes(out.params, level);
    out.pixelData.resize(static_cast<size_t>(total));

    if (compress) initEncoders();
    const Bc7Params bc7 = bc7Params(isSrgbFormat(params.internalFormat));

    uint8_t* write = out.pixelData.data();
    for (uint32_t level = 0; level < levels; ++level) {
        const uint64_t bytes = textureLevelBytes(out.params, level);
        if (compress) {
            const LevelTexels texels{
                chain[level].data(),
                mipExtent(params.width, level),
                mipExtent(params.height, level),
                channelsOf(params.internalFormat)
            };
            encodeLevel(texels, out.params.internalFormat, bc7, write);
        } else {
            std::memcpy(write, chain[level].data(), static_cast<size_t>(bytes));
        }
        write += bytes;
    }
}

} // namespace

bool bakeTexture(
    const TextureAsset& source,
    TextureAsset& out,
    const TextureAsset* roughnessNormal,
    bool compress
) {
    const TextureParams& params = source.params;

    if (params.mipLevels != 1 || isCompressedFormat(params.internalFormat)) {
        out.params    = params;
        out.pixelData = source.pixelData;
        return true;
    }

    const uint32_t channels = channelsOf(params.internalFormat);
    const uint64_t texel    = texelBytes(params.internalFormat);
    const uint64_t expected = static_cast<uint64_t>(params.width) * params.height * texel;
    if (params.width == 0 || params.height == 0 || source.pixelData.size() != expected) {
        LOG_ERROR(
            "Texture '%s': %zu pixel byte(s) are not %ux%u texels of %u byte(s)",
            source.name().c_str(),
            source.pixelData.size(),
            params.width,
            params.height,
            static_cast<unsigned>(texel)
        );
        return false;
    }

    const Filtering filtering = source.usage() == TextureUsage::Normal && channels == 2
        ? Filtering::Normal
        : isSrgbFormat(params.internalFormat) ? Filtering::Color : Filtering::Data;

    // Each level is filtered from the plain roughness of the one above, so that the bumps are not counted twice.
    const NormalPyramid pyramid = roughnessNormal && filtering == Filtering::Data && channels >= 2
        ? buildNormalPyramid(*roughnessNormal)
        : NormalPyramid{};

    const uint32_t levels = params.generateMipmaps ? mipChainLength(params.width, params.height) : 1;
    std::vector<std::vector<uint8_t>> chain(levels);
    if (!filterChain(source, filtering, pyramid, chain)) return false;
    storeChain(source, chain, compress, out);
    return true;
}

} // namespace Vkm::Engine::Cook

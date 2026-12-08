// What the cook makes of a texture: its mip chain, block-compressed where it can be.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <vector>

#include <glm/gtc/packing.hpp>

#include "cook/texture/texture_bake.h"
#include "io/asset/cooked/asset_cook.h"
#include "resource/asset/texture_asset.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

TextureAsset decoded(
    uint32_t width,
    uint32_t height,
    TextureInternalFormat format,
    std::vector<uint8_t> pixels,
    TextureFilterOverride filter = TextureFilterOverride::None
) {
    TextureAsset texture;
    texture.params.width          = width;
    texture.params.height         = height;
    texture.params.internalFormat = format;
    texture.params.wrapS          = TextureWrapMode::Repeat;
    texture.params.wrapT          = TextureWrapMode::Repeat;
    texture.params.filterOverride = filter;
    texture.pixelData             = std::move(pixels);
    return texture;
}

size_t levelAt(const TextureAsset& texture, uint32_t level) {
    size_t at = 0;
    for (uint32_t l = 0; l < level; ++l) at += textureLevelBytes(texture.params, l);
    return at;
}

uint32_t standingAt(const TextureAsset& texture, uint32_t level) {
    const size_t at = levelAt(texture, level);
    const uint32_t count = mipExtent(texture.params.width, level) * mipExtent(texture.params.height, level);
    uint32_t standing = 0;
    for (uint32_t i = 0; i < count; ++i) standing += texture.pixelData[at + i * 4 + 3] >= 128;
    return standing;
}

std::vector<uint8_t> halfBytes(const std::vector<float>& values) {
    std::vector<uint8_t> bytes(values.size() * sizeof(uint16_t));
    for (size_t i = 0; i < values.size(); ++i) {
        const uint16_t half = glm::packHalf1x16(values[i]);
        std::memcpy(&bytes[i * sizeof(uint16_t)], &half, sizeof(uint16_t));
    }
    return bytes;
}

std::vector<float> halvesAt(const TextureAsset& texture, size_t at, size_t count) {
    std::vector<float> values(count);
    for (size_t i = 0; i < count; ++i) {
        uint16_t half = 0;
        std::memcpy(&half, &texture.pixelData[at + i * sizeof(uint16_t)], sizeof(uint16_t));
        values[i] = glm::unpackHalf1x16(half);
    }
    return values;
}

std::vector<uint8_t> tilted(float degrees) {
    const float r = degrees * 3.14159265f / 180.0f;
    return {static_cast<uint8_t>(std::lround((std::sin(r) * 0.5f + 0.5f) * 255.0f)), 128};
}

TextureAsset bumpy(TextureFilterOverride filter = TextureFilterOverride::Nearest) {
    std::vector<uint8_t> pixels;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const std::vector<uint8_t> n = tilted((x + y) % 2 ? 80.0f : 10.0f);
            pixels.insert(pixels.end(), n.begin(), n.end());
        }
    }
    return decoded(8, 8, TextureInternalFormat::RG8, std::move(pixels), filter);
}

} // namespace

TEST("a baked texture holds its whole mip chain in the block format its texels suit, and reads back the same") {
    struct Case {
        const char*           name;
        TextureInternalFormat from;
        int                   channels;
        TextureInternalFormat to;
    };
    using F = TextureInternalFormat;
    const std::vector<Case> cases = {
        {"color", F::SRGBA8, 4, F::BC7SRGBA}, {"opaque color", F::SRGB8, 3, F::BC7SRGBA},
        {"mask", F::RGBA8, 4, F::BC7RGBA},    {"packed data", F::RGB8, 3, F::BC7RGBA},
        {"gray data", F::R8, 1, F::BC4R},     {"normal", F::RG8, 2, F::BC5RG},
    };
    for (const Case& c : cases) {
        std::printf("  %s\n", c.name);
        std::vector<uint8_t> pixels(16 * 8 * c.channels);
        for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<uint8_t>(i * 13);
        const TextureAsset source = decoded(16, 8, c.from, pixels);
        TextureAsset baked;
        REQUIRE(Cook::bakeTexture(source, baked));
        CHECK(baked.params.internalFormat == c.to);
        CHECK(baked.params.mipLevels == 5);  // from 16x8 down to 1x1
        CHECK(baked.usage() == source.usage());
        CHECK(baked.params.wrapS == TextureWrapMode::Repeat);
        CHECK(findTextureFault(baked).empty());

        const std::filesystem::path path = scratch() / (std::string(c.name) + ".vkmc");
        REQUIRE(AssetCook::writeTexture(path, baked));
        TextureAsset back;
        REQUIRE(AssetCook::readTexture(path, back));
        CHECK(back.params.internalFormat == baked.params.internalFormat);
        CHECK(back.params.mipLevels == baked.params.mipLevels);
        CHECK(back.pixelData == baked.pixelData);
    }

    TextureAsset pixelArt;
    const auto nearest = TextureFilterOverride::Nearest;
    const std::vector<uint8_t> gray(256, 90);
    REQUIRE(Cook::bakeTexture(decoded(8, 8, F::SRGBA8, gray, nearest), pixelArt));
    CHECK(pixelArt.params.internalFormat == F::SRGBA8);
    CHECK(pixelArt.params.mipLevels == 4);
    CHECK(pixelArt.pixelData.size() == (64 + 16 + 4 + 1) * 4);
    TextureAsset tiny;
    REQUIRE(Cook::bakeTexture(decoded(2, 2, F::RGBA8, std::vector<uint8_t>(16, 3)), tiny));
    CHECK(tiny.params.internalFormat == F::RGBA8);
    CHECK(tiny.params.mipLevels == 2);
    TextureAsset flat = decoded(8, 8, F::R8, std::vector<uint8_t>(64, 7));
    flat.params.generateMipmaps = false;
    TextureAsset one;
    REQUIRE(Cook::bakeTexture(flat, one));
    CHECK(one.params.mipLevels == 1);
    CHECK(one.params.internalFormat == F::BC4R);

    for (uint32_t level = 0; level < 4; ++level) {
        const size_t at = levelAt(pixelArt, level);
        CHECK(pixelArt.pixelData[at] == 90);
        CHECK(pixelArt.pixelData[at + 3] == 90);
    }
    TextureAsset broken = decoded(8, 8, F::RGBA8, std::vector<uint8_t>(255, 1));
    CHECK(!Cook::bakeTexture(broken, one));
}

TEST("a baked normal map's levels stay directions, and a roughness map takes the bumps they average away") {
    TextureAsset normals;
    REQUIRE(Cook::bakeTexture(bumpy(), normals));
    REQUIRE(normals.params.internalFormat == TextureInternalFormat::RG8);
    REQUIRE(normals.params.mipLevels == 4);
    // Every texel averages the two leans into a unit direction at 45 degrees. A plain average is shorter.
    for (uint32_t level = 1; level < 4; ++level) {
        const size_t at = levelAt(normals, level);
        for (uint32_t i = 0; i < mipExtent(8, level) * mipExtent(8, level); ++i) {
            const float x = normals.pixelData[at + i * 2] / 127.5f - 1.0f;
            const float y = normals.pixelData[at + i * 2 + 1] / 127.5f - 1.0f;
            CHECK_NEAR(x, std::sin(3.14159265f / 4.0f), 0.015f);
            CHECK_NEAR(y, 0.0f, 0.01f);
        }
    }

    // Smooth texels, a green of 51, over the bumpy normals.
    using F = TextureInternalFormat;
    const auto nearest = TextureFilterOverride::Nearest;
    const TextureAsset smooth = decoded(8, 8, F::RGB8, std::vector<uint8_t>(8 * 8 * 3, 51), nearest);
    const TextureAsset flat   = decoded(8, 8, F::RG8, std::vector<uint8_t>(8 * 8 * 2, 128));
    const TextureAsset bumps  = bumpy(TextureFilterOverride::None);
    TextureAsset alone, overFlat, overBumps;
    REQUIRE(Cook::bakeTexture(smooth, alone));
    REQUIRE(Cook::bakeTexture(smooth, overFlat, &flat));
    REQUIRE(Cook::bakeTexture(smooth, overBumps, &bumps));
    CHECK(overFlat.pixelData == alone.pixelData);
    for (uint32_t l = 0; l < 4; ++l) {
        const size_t at = levelAt(overBumps, l);
        // Each texel of the top level covers one normal, so no bump is lost there.
        if (l == 0) CHECK(overBumps.pixelData[at + 1] == 51);
        if (l > 0) CHECK(overBumps.pixelData[at + 1] > 51 + 20);
        CHECK(overBumps.pixelData[at] == 51);      // metal (B) and occlusion (R) are unchanged
        CHECK(overBumps.pixelData[at + 2] == 51);
    }
}

TEST("a cut-out keeps its share standing at every level, to the next whole texel") {
    // One texel in three stands, each of an alpha of its own, as texels of one alpha stand or fall together.
    std::mt19937 noise(1);
    std::vector<uint8_t> pixels;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const uint32_t alpha = noise() % 64;
            const bool opaque    = noise() % 3 == 0;
            pixels.insert(pixels.end(), {uint8_t(x * 8), uint8_t(y * 8), 60, uint8_t(opaque ? 255 - alpha : alpha)});
        }
    }
    const auto nearest  = TextureFilterOverride::Nearest;
    TextureAsset leaves = decoded(32, 32, TextureInternalFormat::SRGBA8, pixels, nearest);
    leaves.alpha = TextureAlpha::CutOut;
    TextureAsset baked;
    TextureAsset blended;
    REQUIRE(Cook::bakeTexture(leaves, baked));
    leaves.alpha = TextureAlpha::Blended;
    REQUIRE(Cook::bakeTexture(leaves, blended));
    const uint32_t standing = standingAt(baked, 0);
    for (uint32_t level = 1; level <= 5; ++level) {
        const uint32_t across = 1u << (2 * level);  // the texels of the top that one of this level covers
        std::printf("  level %u: %u, blended %u\n", level, standingAt(baked, level), standingAt(blended, level));
        CHECK(standingAt(baked, level) == (standing + across - 1) / across);
    }
    CHECK(standingAt(blended, 3) * 64u * 2u < standing);
    TextureAsset opaque;
    const std::vector<uint8_t> plain(192, 200);
    REQUIRE(Cook::bakeTexture(decoded(8, 8, TextureInternalFormat::SRGB8, plain, nearest), opaque));
    CHECK(opaque.pixelData[levelAt(opaque, 3)] == 200);
}

TEST("a sparse cut-out, one texel standing in a thousand, keeps one standing down to its last level") {
    std::vector<uint8_t> pixels(32 * 32 * 4, 0);
    pixels[(9 * 32 + 21) * 4 + 3] = 255;
    const auto nearest = TextureFilterOverride::Nearest;
    TextureAsset fence = decoded(32, 32, TextureInternalFormat::SRGBA8, pixels, nearest);
    fence.alpha = TextureAlpha::CutOut;
    TextureAsset baked;
    REQUIRE(Cook::bakeTexture(fence, baked));
    // The last level averages to a thousandth of full alpha, so reaching the cutoff takes a scale above 500.
    for (uint32_t level = 0; level <= 5; ++level) CHECK(standingAt(baked, level) == 1u);
}

TEST("a blended image's opaque inside stays opaque at every level, and its soft glow keeps its strength") {
    // A logo: an opaque disc in a faint glow whose alpha is below the cutoff. Keeping a cut-out's coverage would scale down the alpha of the disc too.
    constexpr int SIDE = 128;
    std::vector<uint8_t> pixels;
    for (int y = 0; y < SIDE; ++y) {
        for (int x = 0; x < SIDE; ++x) {
            const float out     = std::hypot(x + 0.5f - SIDE / 2.0f, y + 0.5f - SIDE / 2.0f);
            const uint8_t alpha = out < 24.0f ? 255 : out < 60.0f ? 102 : 0;
            pixels.insert(pixels.end(), {255, 255, 255, alpha});
        }
    }
    const TextureAsset logo = decoded(SIDE, SIDE, TextureInternalFormat::SRGBA8, pixels);
    TextureAsset baked;
    REQUIRE(Cook::bakeTexture(logo, baked, nullptr, false));
    REQUIRE(baked.params.internalFormat == TextureInternalFormat::SRGBA8);
    // The middle of the disc and the middle of the glow.
    const auto alphaAt = [&](uint32_t level, float x, float y) {
        const uint32_t side = mipExtent(SIDE, level);
        const auto column = static_cast<uint32_t>(x * side);
        const auto row    = static_cast<uint32_t>(y * side);
        return baked.pixelData[levelAt(baked, level) + (row * side + column) * 4 + 3];
    };
    for (uint32_t level = 0; level <= 3; ++level) {
        const int inside = alphaAt(level, 0.5f, 0.5f);
        const int glow   = alphaAt(level, 0.5f, 0.83f);
        std::printf("  level %u: inside %d, glow %d\n", level, inside, glow);
        CHECK(inside == 255);
        CHECK(std::abs(glow - 102) <= 1);
    }
}

TEST("a color image without alpha is whole in every block, so nothing behind a blended surface shines through it") {
    // Slopes, which one line through a block's colors fits.
    constexpr int SIDE = 64;
    std::vector<uint8_t> pixels;
    for (int y = 0; y < SIDE; ++y) {
        for (int x = 0; x < SIDE; ++x) pixels.insert(pixels.end(), {uint8_t(x * 3), uint8_t(x + y), uint8_t(40 + y * 2)});
    }
    TextureAsset baked;
    REQUIRE(Cook::bakeTexture(decoded(SIDE, SIDE, TextureInternalFormat::SRGB8, pixels), baked));
    REQUIRE(baked.params.internalFormat == TextureInternalFormat::BC7SRGBA);
    int smooth = 0;
    int whole  = 0;
    for (size_t at = 0; at < baked.pixelData.size(); at += 16) {
        uint64_t block[2];
        std::memcpy(block, &baked.pixelData[at], sizeof(block));
        // Only mode 6 can miss full alpha: 7 bits for each of its two ends, then the lowest bit of each.
        if ((block[0] & 0x7F) != 0x40) continue;
        ++smooth;
        whole += block[0] >> 49 == 0x7FFF && (block[1] & 1) == 1 ? 1 : 0;
    }
    std::printf("  %d blocks in mode 6, %d of full alpha\n", smooth, whole);
    CHECK(smooth > 0);
    CHECK(whole == smooth);
}

TEST("half floats bake a chain of half floats, each level the mean of what it covers, a sun not rung below the sky") {
    // A sun far above the sky's 1, exact as a half float. A sharper filter would ring below zero around it.
    std::vector<float> sky(8 * 8 * 4, 1.0f);
    sky[0] = 49152.0f;
    using F = TextureInternalFormat;
    const TextureAsset source = decoded(8, 8, F::RGBA16F, halfBytes(sky));
    TextureAsset baked;
    REQUIRE(Cook::bakeTexture(source, baked));
    CHECK(baked.params.internalFormat == F::RGBA16F);
    CHECK(baked.params.mipLevels == 4);
    CHECK(findTextureFault(baked).empty());
    float sun = sky[0];
    for (uint32_t level = 1; level < 4; ++level) {
        sun = (sun + 3.0f) / 4.0f;
        const size_t count = static_cast<size_t>(mipExtent(8, level)) * mipExtent(8, level) * 4;
        const std::vector<float> held = halvesAt(baked, levelAt(baked, level), count);
        std::printf("  level %u: the sun's texel %.2f\n", level, held[0]);
        CHECK_NEAR(held[0], sun, sun / 1024.0f);
        CHECK(*std::min_element(held.begin(), held.end()) >= 1.0f);
    }

    std::vector<float> heights(16 * 8);
    for (size_t i = 0; i < heights.size(); ++i) heights[i] = static_cast<float>(i % 7) / 6.0f;
    TextureAsset gray;
    REQUIRE(Cook::bakeTexture(decoded(16, 8, F::R16F, halfBytes(heights)), gray));
    CHECK(gray.params.internalFormat == F::R16F);
    CHECK(gray.params.mipLevels == 5);
    for (const TextureAsset* texture : {&baked, &gray}) {
        const std::filesystem::path path = scratch() / "half.vkmc";
        REQUIRE(AssetCook::writeTexture(path, *texture));
        TextureAsset back;
        REQUIRE(AssetCook::readTexture(path, back));
        CHECK(back.params.internalFormat == texture->params.internalFormat);
        CHECK(back.pixelData == texture->pixelData);
    }
}

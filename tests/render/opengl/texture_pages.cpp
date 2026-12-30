// Textures on the graphics card, in the pages that they share: each holds what it was given, put up at once, in pieces or in one region.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

#include "vkm_opengl/core/gl.h"
#include <glm/gtc/packing.hpp>

#include "vkm_opengl/buffer/fence.h"
#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/shader/shader_sources.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_asset_programs.h"
#include "asset/gl_asset_texture.h"
#include "asset/gl_spent_textures.h"
#include "asset/gl_texture_conversion.h"
#include "asset/gl_upload_sizes.h"
#include "gl_shader_constants.h"
#include "resource/asset/texture_asset.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/uploads.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr uint32_t SIDE_X = 4;
constexpr uint32_t SIDE_Y = 2;

template<typename Value>
TextureAsset halfTexture(TextureInternalFormat format, uint32_t levels, Value&& value) {
    TextureAsset texture;
    texture.params.width          = SIDE_X;
    texture.params.height         = SIDE_Y;
    texture.params.internalFormat = format;
    texture.params.mipLevels      = levels;
    const uint32_t channels = channelsOf(format);
    for (uint32_t level = 0; level < levels; ++level) {
        for (uint32_t t = 0; t < mipExtent(SIDE_X, level) * mipExtent(SIDE_Y, level); ++t) {
            for (uint32_t c = 0; c < channels; ++c) {
                const uint16_t half = glm::packHalf1x16(value(level, t, c));
                const auto* bytes   = reinterpret_cast<const uint8_t*>(&half);
                texture.pixelData.insert(texture.pixelData.end(), bytes, bytes + sizeof(half));
            }
        }
    }
    return texture;
}

TextureAsset carried(TextureInternalFormat format, uint32_t width, uint32_t height) {
    TextureAsset texture;
    texture.params.width          = width;
    texture.params.height         = height;
    texture.params.internalFormat = format;
    texture.params.mipLevels      = mipChainLength(width, height);
    for (uint32_t level = 0; level < texture.params.mipLevels; ++level) {
        const uint64_t bytes = textureLevelBytes(texture.params, level);
        for (uint64_t i = 0; i < bytes; ++i) texture.pixelData.push_back(static_cast<uint8_t>((i + level) * 2654435761u >> 24));
    }
    return texture;
}

uint32_t redAt(const GLTexturePlace& place) {
    const std::vector<float> texel = readTexels(*place.page, 0, place.layer, 4);
    return static_cast<uint32_t>(texel[0] * 255.0f + 0.5f);
}

} // namespace

TEST("a half-float texture reaches the GPU as it is held: light past 1 at every level, and one channel read as gray") {
    const Device device;

    // Exact as halves: whole numbers below 2048, and 60000, a multiple of the 32 they step by up there.
    const auto light = [](uint32_t level, uint32_t texel, uint32_t channel) {
        if (level == 0 && texel == 0 && channel == 0) return 60000.0f;
        return static_cast<float>(256 * (level + 1) + texel * 4 + channel);
    };
    const TextureAsset sky = halfTexture(TextureInternalFormat::RGBA16F, 3, light);
    REQUIRE(findTextureFault(sky).empty());
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const GLAssetTexture uploadedSky(pages, sky);
    REQUIRE(uploadedSky.written());
    const GLTexturePlace& skyAt = uploadedSky.place();
    for (uint32_t level = 0; level < 3; ++level) {
        const std::vector<float> held = readTexels(*skyAt.page, level, skyAt.layer, 4);
        std::vector<float> wanted;
        for (uint32_t i = 0; i < held.size(); ++i) wanted.push_back(light(level, i / 4, i % 4));
        CHECK(held == wanted);
    }

    const auto height = [](uint32_t, uint32_t texel, uint32_t) { return static_cast<float>(texel) / 8.0f; };
    const TextureAsset ground = halfTexture(TextureInternalFormat::R16F, 1, height);
    const GLAssetTexture uploadedGround(pages, ground);
    const GLTexturePlace& groundAt = uploadedGround.place();
    const std::vector<float> held  = readTexels(*groundAt.page, 0, groundAt.layer, 1);
    for (uint32_t texel = 0; texel < held.size(); ++texel) CHECK(held[texel] == height(0, texel, 0));
    GLint swizzle[4] = {};
    glGetTextureParameteriv(groundAt.page->id(), GL_TEXTURE_SWIZZLE_RGBA, swizzle);
    CHECK(swizzle[0] == GL_RED);
    CHECK(swizzle[1] == GL_RED);
    CHECK(swizzle[2] == GL_RED);
    CHECK(swizzle[3] == GL_ONE);
}

TEST("textures of one size share pages, which grow with them, and a page goes with the last texture in it") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    const TextureAsset small = solid({1, 0, 0, 255});
    const GLTexturePages::Kind kind = GLTexturePages::kindOf(small.params);
    const GLAssetTexture other(pages, solid({1, 0, 0, 255}, 8));
    std::vector<std::unique_ptr<GLAssetTexture>> held;
    for (int i = 0; i < 4; ++i) held.push_back(std::make_unique<GLAssetTexture>(pages, small));
    // Pages of 1, 1 and 2 layers, and none ahead of need. One made for textures that never come stays while a texture of the kind is held.
    CHECK(pages.layersOf(kind) == 4u);
    CHECK(pages.pageCount() == 4u);
    pages.grow(kind, 4);
    held.resize(1);
    letGo(pages);
    CHECK(pages.layersOf(kind) == 1u + 4u);
    held.clear();
    letGo(pages);
    CHECK(pages.layersOf(kind) == 0u);
    CHECK(pages.pageCount() == 1u);

    // Three pages again, the last two textures sharing the third.
    for (uint8_t i = 0; i < 4; ++i) held.push_back(std::make_unique<GLAssetTexture>(pages, solid({i, 0, 0, 255})));
    REQUIRE(pages.pageCount() == 4u);
    REQUIRE(held[2]->place().page == held[3]->place().page);
    const GLTexturePlace freed = held[2]->place();
    held[2].reset();
    // Held while the frame that let it go may be in flight.
    for (uint32_t frame = 0; frame < Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT; ++frame) {
        pages.endFrame();
        CHECK(pages.grows(kind));
    }
    pages.endFrame();
    CHECK(!pages.grows(kind));
    auto taker = std::make_unique<GLAssetTexture>(pages, solid({99, 0, 0, 255}));
    CHECK(taker->place() == freed);
    CHECK(redAt(freed) == 99);
    CHECK(redAt(held[3]->place()) == 3);
    // The second page goes with its one texture, once free. The third has one left, so it stays.
    const GLTexturePlace first = held[0]->place();
    held[3].reset();
    held[1].reset();
    CHECK(pages.pageCount() == 4u);
    letGo(pages);
    CHECK(pages.pageCount() == 3u);
    CHECK(held[0]->place() == first);
    CHECK(redAt(first) == 0);

    // Made again at another size, the last of its kind moves to that size's pages; at its own size it stays.
    taker.reset();
    GLAssetTexture& moved = *held[0];
    moved.update(solid({20, 0, 0, 255}, 8));
    letGo(pages);
    CHECK(pages.layersOf(kind) == 0u);
    CHECK(moved.place().page->width() == 8);
    CHECK(redAt(moved.place()) == 20);
    const GLTexturePlace there = moved.place();
    moved.update(solid({30, 0, 0, 255}, 8));
    CHECK(moved.place() == there);
    CHECK(redAt(there) == 30);

    // Pages stop doubling at the layers an array is promised. Taken unfilled: 1, 1, 2 ... MOST_LAYERS / 2 hold MOST_LAYERS, then a page holds MOST_LAYERS, and the one after it no more.
    CHECK(GLTexturePages::mostLayers(kind) == GLTexturePages::MOST_LAYERS);
    std::vector<GLTexturePlace> taken;
    for (uint32_t i = 0; i < 2 * GLTexturePages::MOST_LAYERS + 1; ++i) taken.push_back(pages.allocate(kind));
    CHECK(pages.layersOf(kind) == 3 * GLTexturePages::MOST_LAYERS);
    CHECK(taken.back().page->layers() == GLTexturePages::MOST_LAYERS);
    for (const GLTexturePlace& place : taken) pages.release(place);
    letGo(pages);
    CHECK(pages.layersOf(kind) == 0u);

    // A 2048 texel RGBA8 chain: as many as PAGE_BYTES holds whole, and pages of them that stop doubling there.
    GLTexturePages::Kind large = kind;
    large.width  = 2048;
    large.height = 2048;
    large.levels = 12;
    uint64_t chain = 0;
    for (uint32_t level = 0; level < large.levels; ++level) chain += uint64_t(4) * (2048 >> level) * (2048 >> level);
    const uint32_t most = GLTexturePages::mostLayers(large);
    REQUIRE(most > 1u);
    CHECK(most == PAGE_BYTES / chain);
    GLTexturePlace last;
    while (pages.layersOf(large) < 2 * most + 1) last = pages.allocate(large);
    CHECK(last.page->layers() == most);
    // A layer past PAGE_BYTES still goes up, a page of its own.
    GLTexturePages::Kind huge = large;
    huge.format = TextureInternalFormat::RGBA16F;
    huge.width  = 8192;
    huge.height = 8192;
    huge.levels = 14;
    CHECK(GLTexturePages::mostLayers(huge) == 1);
}

TEST("a chain built at upload is each level the mean of the area its texels lie over in the level above, at odd sides and one texel across too, in linear light where it holds color") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    // How much of texel @p at of a side of @p extent texels lies over texel @p above of the side of @p wide texels above it.
    const auto share = [](uint32_t at, uint32_t extent, uint32_t above, uint32_t wide) {
        const double texel = static_cast<double>(wide) / extent;
        return std::max(std::min((at + 1) * texel, above + 1.0) - std::max(at * texel, static_cast<double>(above)), 0.0) / texel;
    };
    for (const glm::uvec2 side : {glm::uvec2(8, 8), glm::uvec2(7, 5), glm::uvec2(5, 1), glm::uvec2(1, 6), glm::uvec2(1025, 1025)}) {
        for (const TextureInternalFormat format : {TextureInternalFormat::RGBA8, TextureInternalFormat::SRGBA8}) {
            const GLAssetTexture uploaded(pages, noise(format, side.x, side.y));
            const std::vector<std::vector<uint32_t>> held = levelsOf(uploaded.place());
            REQUIRE(held.size() == mipChainLength(side.x, side.y));
            const bool srgb = isSrgbFormat(format);
            std::array<double, 256> linear{};
            for (uint32_t byte = 0; byte < linear.size(); ++byte) {
                const double c = byte / 255.0;
                linear[byte] = !srgb ? c : c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
            }
            const auto encoded = [&](double c) {
                const double e = !srgb ? c : c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
                return static_cast<uint32_t>(std::lround(e * 255.0));
            };
            // From the level above as it is held, a step either way for the store's rounding; alpha is linear.
            uint32_t worst = 0;
            for (uint32_t level = 1; level < held.size(); ++level) {
                const glm::uvec2 extent(mipExtent(side.x, level), mipExtent(side.y, level));
                const glm::uvec2 above(mipExtent(side.x, level - 1), mipExtent(side.y, level - 1));
                for (uint32_t y = 0; y < extent.y; ++y) for (uint32_t x = 0; x < extent.x; ++x) {
                    glm::dvec4 mean(0.0);
                    for (uint32_t v = 2 * y; v < std::min(2 * y + 3, above.y); ++v) for (uint32_t u = 2 * x; u < std::min(2 * x + 3, above.x); ++u) {
                        const uint32_t* texel = &held[level - 1][(v * above.x + u) * 4];
                        mean += share(x, extent.x, u, above.x) * share(y, extent.y, v, above.y) * glm::dvec4(linear[texel[0]], linear[texel[1]], linear[texel[2]], texel[3] / 255.0);
                    }
                    for (uint32_t c = 0; c < 4; ++c) {
                        const uint32_t wanted = c == 3 ? static_cast<uint32_t>(std::lround(mean.w * 255.0)) : encoded(mean[c]);
                        const uint32_t got    = held[level][(y * extent.x + x) * 4 + c];
                        worst = std::max(worst, got > wanted ? got - wanted : wanted - got);
                    }
                }
            }
            std::printf("  %ux%u: %u off at the most\n", side.x, side.y, worst);
            CHECK(worst <= 1u);
        }
    }
}

TEST("a texture holds what it was given, put up at once or in pieces, through memory that does not grow with it") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    Written written;
    written.watch(true);
    // The smallest first: every later one goes through the buffers it went through.
    const GLAssetTexture smallest(pages, solid({1, 2, 3, 255}));
    const uint64_t held = bufferBytes();
    REQUIRE(held > 0u);
    const auto rowHeight = [](TextureInternalFormat format) { return isCompressedFormat(format) ? 4u : 1u; };
    for (const TextureInternalFormat format : {TextureInternalFormat::RGBA8, TextureInternalFormat::BC7SRGBA}) {
        const TextureAsset wide = carried(format, 2048, 2048);
        REQUIRE(wide.pixelData.size() > 2 * BAND_BYTES);
        const GLAssetTexture whole(pages, wide);
        CHECK(pixelsOf(whole.place(), wide.params) == wide.pixelData);
        // Given all it may, a piece carries at most a band of a level's rows.
        GLAssetTexture coming(pages);
        coming.begin(wide);
        uint32_t pieces = 0;
        for (; !coming.written(); ++pieces) CHECK(coming.put(wide, UINT64_MAX) <= BAND_BYTES);
        uint32_t wanted = 0;
        for (uint32_t level = 0; level < wide.params.mipLevels; ++level) {
            const uint64_t band = BAND_BYTES / rowBytesOf(format, mipExtent(wide.params.width, level));
            const uint64_t rows = (mipExtent(wide.params.height, level) + rowHeight(format) - 1) / rowHeight(format);
            wanted += static_cast<uint32_t>((rows + band - 1) / band);
        }
        CHECK(pieces == wanted);
        CHECK(pixelsOf(coming.place(), wide.params) == wide.pixelData);
    }
    CHECK(bufferBytes() <= held);
    // The stream was made with the pages: no upload makes it.
    CHECK(written.made() == 0u);

    // Built, three channels stored as four at odd sides, and carried, of texels and of blocks.
    const std::array<TextureAsset, 5> textures = {
        noise(TextureInternalFormat::SRGBA8, 1024, 8),
        noise(TextureInternalFormat::RGB8, 1023, 7),
        carried(TextureInternalFormat::RGBA8, 1024, 8),
        carried(TextureInternalFormat::BC7SRGBA, 1022, 30),
        carried(TextureInternalFormat::BC4R, 2048, 32),
    };
    for (const TextureAsset& texture : textures) {
        const GLAssetTexture whole(pages, texture);
        GLAssetTexture coming(pages);
        coming.begin(texture);
        REQUIRE(coming.least() == GLAssetTexture::leastOf(texture));
        uint32_t pieces = 0;
        for (; !coming.written(); ++pieces) {
            const uint64_t least = coming.least();
            CHECK(coming.put(texture, least) == least);
        }
        // A piece a row of every level, carried or built.
        const uint32_t high = rowHeight(texture.params.internalFormat);
        uint32_t wanted     = 0;
        for (uint32_t level = 0; level < GLTexturePages::kindOf(texture.params).levels; ++level) wanted += (mipExtent(texture.params.height, level) + high - 1) / high;
        CHECK(pieces == wanted);
        CHECK(coming.least() == 0u);
        CHECK(coming.put(texture, UINT64_MAX) == 0u);
        CHECK(pixelsOf(coming.place(), texture.params) == texture.pixelData);
        CHECK(apart(coming.place(), whole.place()) == "");
    }
}

TEST("a region of a texture written again changes its texels there alone, and every texel of each level built below them that the region reaches") {
    Vkm::OpenGL::setShaderSources(shaderSources());
    const Device device;
    GLAssetPrograms uploads;
    GLTexturePages pages(1.0f, uploads.levels);
    struct Case { uint32_t width, height; GridRegion region; };
    std::vector<Case> cases = {{16, 16, {5, 6, 9, 8}}, {13, 11, {0, 7, 3, 10}}, {1025, 1025, {511, 1024, 514, 1024}}, {1025, 1025, {3, 2, 1020, 1019}}};
    // Every texel alone, of odd sides, even ones and one texel across.
    for (const glm::ivec2 side : {glm::ivec2(9, 7), glm::ivec2(6, 8), glm::ivec2(5, 1)}) {
        for (int i = 0; i < side.x * side.y; ++i) {
            cases.push_back({static_cast<uint32_t>(side.x), static_cast<uint32_t>(side.y), {i % side.x, i / side.x, i % side.x, i / side.x}});
        }
    }
    for (const Case& each : cases) {
        const TextureAsset before = noise(TextureInternalFormat::SRGBA8, each.width, each.height);
        TextureAsset after = noise(TextureInternalFormat::SRGBA8, each.width, each.height, 77);
        TextureAsset said  = before;
        for (int j = each.region.j0; j <= each.region.j1; ++j) {
            for (int i = each.region.i0; i <= each.region.i1; ++i) {
                const size_t at = (static_cast<size_t>(j) * each.width + static_cast<size_t>(i)) * 4;
                std::copy_n(after.pixelData.begin() + static_cast<std::ptrdiff_t>(at), 4, said.pixelData.begin() + static_cast<std::ptrdiff_t>(at));
            }
        }
        GLAssetTexture written(pages, before);
        REQUIRE(written.canWriteRegion(after));
        const uint64_t upload = written.uploadId();
        // Its texels changed everywhere, and the region alone said: what was said is what moves.
        written.update(after, each.region);
        const GLAssetTexture whole(pages, said);
        CHECK(apart(written.place(), whole.place()) == "");
        CHECK(written.uploadId() != upload);
    }
    // One that carries its chain, or of a block format, takes none.
    const TextureAsset chain = carried(TextureInternalFormat::RGBA8, 4, 4);
    TextureAsset blocks = carried(TextureInternalFormat::BC7SRGBA, 4, 4);
    blocks.params.mipLevels = 1;
    blocks.pixelData.resize(textureLevelBytes(blocks.params, 0));
    for (const TextureAsset* none : {&chain, static_cast<const TextureAsset*>(&blocks)}) CHECK(!GLAssetTexture(pages, *none).canWriteRegion(*none));
}

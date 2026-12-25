// Images, folders of maps and sounds, imported as the editor imports them.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include <glm/gtc/packing.hpp>

#include "import/material_import.h"
#include "import/texture_import.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/project/roots.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/scratch.h"

using namespace Vkm::Audio;
using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

std::vector<uint8_t> texels(int channels) {
    std::vector<uint8_t> out(static_cast<size_t>(8 * channels));
    for (size_t i = 0; i < out.size(); ++i) out[i] = static_cast<uint8_t>(17 + i * 29);
    return out;
}

std::vector<uint8_t> stored(const std::vector<uint8_t>& from, int fileChannels, int channels) {
    std::vector<uint8_t> out;
    for (size_t row = 2; row-- > 0;) {
        for (size_t t = row * 4; t < row * 4 + 4; ++t) {
            const uint8_t* texel = &from[t * fileChannels];
            uint8_t rgba[4] = {texel[0], texel[0], texel[0], 255};
            if (fileChannels == 2) rgba[3] = texel[1];
            if (fileChannels >= 3) rgba[1] = texel[1], rgba[2] = texel[2];
            if (fileChannels == 4) rgba[3] = texel[3];
            out.insert(out.end(), rgba, rgba + channels);
        }
    }
    return out;
}

std::vector<float> halvesOf(const TextureAsset& texture) {
    std::vector<float> out(texture.pixelData.size() / sizeof(uint16_t));
    for (size_t i = 0; i < out.size(); ++i) {
        uint16_t half = 0;
        std::memcpy(&half, &texture.pixelData[i * sizeof(uint16_t)], sizeof(uint16_t));
        out[i] = glm::unpackHalf1x16(half);
    }
    return out;
}

} // namespace

TEST("png, jpg, tga and bmp files decode as color, data or a normal, each stored as it means, and load as they decode") {
    const auto root = openCookingProject();
    struct File {
        const char* ref;
        int         channels;
    };
    const std::vector<File> files = {
        {"assets/gray.png", 1}, {"assets/gray_alpha.png", 2}, {"assets/rgb.png", 3}, {"assets/rgba.png", 4},
        {"assets/rgb.tga", 3},  {"assets/rgba.tga", 4},       {"assets/rgb.bmp", 3},
    };
    for (const File& file : files) writeImage(root / file.ref, 4, 2, file.channels, texels(file.channels));

    struct Way {
        TextureUsage          usage;
        int                   channels[5];  // channels stored for a file of 0 to 4 channels
        TextureInternalFormat formats[5];
    };
    using F = TextureInternalFormat;
    const std::vector<Way> ways = {
        // There is no sRGB format of one channel, and a gray and alpha image stored as RG would sample no alpha.
        {TextureUsage::Color, {0, 4, 4, 3, 4}, {F::Count, F::SRGBA8, F::SRGBA8, F::SRGB8, F::SRGBA8}},
        {TextureUsage::Data, {0, 1, 4, 3, 4}, {F::Count, F::R8, F::RGBA8, F::RGB8, F::RGBA8}},
        // The shader rebuilds z.
        {TextureUsage::Normal, {0, 2, 2, 2, 2}, {F::Count, F::RG8, F::RG8, F::RG8, F::RG8}},
    };
    for (const File& file : files) {
        for (const Way& way : ways) {
            std::printf("  %s as %d\n", file.ref, static_cast<int>(way.usage));
            TextureAsset texture;
            REQUIRE(decodeTextureFile((root / file.ref).string(), way.usage, texture).empty());
            const int kept = way.channels[file.channels];
            CHECK(texture.params.width == 4);
            CHECK(texture.params.height == 2);
            CHECK(texture.params.internalFormat == way.formats[file.channels]);
            CHECK(texture.usage() == way.usage);
            CHECK(texture.isSrgb() == (way.usage == TextureUsage::Color));
            const std::vector<uint8_t> source = texels(file.channels);
            CHECK(texture.pixelData == stored(source, file.channels, kept));
            CHECK(findTextureFault(texture).empty());
        }
    }

    // Within a jpg's rounding error.
    std::vector<uint8_t> flat;
    for (int t = 0; t < 8; ++t) flat.insert(flat.end(), {200, 100, 50});
    writeImage(root / "assets/flat.jpg", 4, 2, 3, flat);
    TextureAsset jpg;
    REQUIRE(decodeTextureFile((root / "assets/flat.jpg").string(), TextureUsage::Color, jpg).empty());
    CHECK(jpg.params.internalFormat == TextureInternalFormat::SRGB8);
    for (size_t i = 0; i < jpg.pixelData.size(); ++i) {
        const int want = i % 3 == 0 ? 200 : i % 3 == 1 ? 100 : 50;
        CHECK(std::abs(jpg.pixelData[i] - want) <= 2);
    }

    // Too small to compress, and with one level.
    writeText(root / "assets/rgb.png.import", R"({"mips": false})");
    ResourceManager resources;
    const TextureHandle loaded = loadTexture("assets/rgb.png", {TextureUsage::Data, {}}, resources);
    REQUIRE(loaded);
    REQUIRE(awaitAsyncLoads(resources));
    TextureAsset decoded;
    REQUIRE(decodeTextureFile((root / "assets/rgb.png").string(), TextureUsage::Data, decoded).empty());
    CHECK(resources.get(loaded).params.internalFormat == F::RGB8);
    CHECK(resources.get(loaded).params.mipLevels == 1);
    CHECK(resources.get(loaded).pixelData == decoded.pixelData);
}

TEST("an .hdr's light and a 16-bit png's levels read as data are kept as half floats, as color or a normal as bytes") {
    const auto root = openCookingProject();
    // The top row first. The .hdr's values are exact with one exponent for all three channels.
    writeHdr(root / "assets/sky.hdr", 2, 2, {1000, 500, 4, 0.75f, 0.5f, 0.25f, 2, 1, 0.5f, 99840, 0, 0});
    writeImage16(root / "assets/height.png", 4, 1, 1, {0, 65535, 16384, 49152});
    writeImage16(root / "assets/table.png", 1, 1, 3, {65535, 32768, 0});
    writeImage16(root / "assets/mask.png", 1, 1, 2, {16384, 65535});

    struct File {
        const char*           ref;
        TextureInternalFormat format;
        std::vector<float>    texels;  ///< As stored, the bottom row first. Gray with alpha and RGB are widened to four channels.
    };
    using F = TextureInternalFormat;
    const std::vector<File> files = {
        // 65504 is the largest half float.
        {"assets/sky.hdr", F::RGBA16F, {2, 1, 0.5f, 1, 65504, 0, 0, 1, 1000, 500, 4, 1, 0.75f, 0.5f, 0.25f, 1}},
        {"assets/height.png", F::R16F, {0, 1, 0.25f, 0.75f}},
        {"assets/table.png", F::RGBA16F, {1, 0.5f, 0, 1}},
        {"assets/mask.png", F::RGBA16F, {0.25f, 0.25f, 0.25f, 1}},
    };
    for (const File& file : files) {
        std::printf("  %s\n", file.ref);
        TextureAsset texture;
        REQUIRE(decodeTextureFile((root / file.ref).string(), TextureUsage::Data, texture).empty());
        CHECK(texture.params.internalFormat == file.format);
        CHECK(texture.usage() == TextureUsage::Data);
        CHECK(findTextureFault(texture).empty());
        const std::vector<float> held = halvesOf(texture);
        REQUIRE(held.size() == file.texels.size());
        for (size_t i = 0; i < held.size(); ++i) CHECK_NEAR(held[i], file.texels[i], 1e-3f);

        writeText(root / AssetName::settingsOf(file.ref), R"({"mips": false})");
        ResourceManager again;
        const TextureHandle loaded = loadTexture(file.ref, {TextureUsage::Data, {}}, again);
        REQUIRE(loaded);
        REQUIRE(awaitAsyncLoads(again));
        CHECK(again.get(loaded).params.internalFormat == file.format);
        CHECK(again.get(loaded).pixelData == texture.pixelData);
    }

    const auto imported = [&](const char* ref, TextureUsage usage) {
        TextureAsset texture;
        REQUIRE(decodeTextureFile((root / ref).string(), usage, texture).empty());
        return texture;
    };
    const TextureAsset color = imported("assets/table.png", TextureUsage::Color);
    CHECK(color.params.internalFormat == F::SRGB8);
    CHECK(color.pixelData == std::vector<uint8_t>({255, 128, 0}));
    CHECK(imported("assets/table.png", TextureUsage::Normal).params.internalFormat == F::RG8);
    CHECK(imported("assets/sky.hdr", TextureUsage::Color).params.internalFormat == F::SRGB8);
}

TEST("an .hdr stored flat decodes whole: every texel of every row as the file holds it") {
    // Flat rows at a width stb_image first tries as run-length encoded: GCC 15.2 broke that path after the first row (modules/CMakeLists.txt).
    constexpr int WIDTH = 64, HEIGHT = 32;
    const auto root     = openCookingProject();
    std::filesystem::create_directories(root / Roots::Folder::assets);
    {
        std::ofstream out(root / "assets/flat.hdr", std::ios::binary);
        out << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " << HEIGHT << " +X " << WIDTH << "\n";
        // At an exponent of 0 the bytes 12, 51 and 128 are 0.046875, 0.19921875 and 0.5, which a half float holds exactly.
        const uint8_t texel[4] = {12, 51, 128, 128};
        for (int i = 0; i < WIDTH * HEIGHT; ++i) out.write(reinterpret_cast<const char*>(texel), 4);
    }

    TextureAsset texture;
    REQUIRE(decodeTextureFile((root / "assets/flat.hdr").string(), TextureUsage::Data, texture).empty());
    const std::vector<float> held = halvesOf(texture);
    REQUIRE(held.size() == static_cast<size_t>(WIDTH * HEIGHT * 4));
    int wrong = 0;
    for (size_t i = 0; i < held.size(); i += 4) {
        wrong += held[i] == 0.046875f && held[i + 1] == 0.19921875f && held[i + 2] == 0.5f ? 0 : 1;
    }
    CHECK(wrong == 0);
}

TEST("an image longer than stb reads is refused, saying how long, and adds nothing") {
    const std::string png = pngBytes(2, 2, 3, std::vector<uint8_t>(12, 90));
    const auto* bytes     = reinterpret_cast<const unsigned char*>(png.data());
    // A size past an int, as a view of a GLB can have.
    const size_t claimed = static_cast<size_t>(std::numeric_limits<int>::max()) + 1;
    TextureAsset texture;
    const std::string why = decodeTextureFromMemory(bytes, claimed, TextureUsage::Color, texture);
    CHECK(why.find(std::to_string(claimed) + " bytes") != std::string::npos);
    CHECK(texture.pixelData.empty());
    CHECK(decodeTextureFromMemory(bytes, png.size(), TextureUsage::Color, texture).empty());
    CHECK(texture.params.width == 2);
}

TEST("a folder of color, normal and roughness maps becomes one material, each map read as it means") {
    const auto root = openCookingProject();
    for (const char* name : {"brick_Color.png", "brick_Normal.png", "brick_Roughness.png", "brick_AO.png"}) {
        writeImage(root / "assets/brick" / name, 4, 2, 3, texels(3));
    }
    writeText(root / "assets/brick/notes.txt", "not a map");
    ResourceManager resources;
    const MaterialHandle brick = loadMaterialFromFolder("assets/brick", resources);
    REQUIRE(brick);
    REQUIRE(awaitAsyncLoads(resources));
    const MaterialAsset& m = resources.get(brick);
    CHECK(m.name() == "assets/brick.material");

    const auto map = [&](TextureHandle handle) {
        return resources.isAlive(handle) ? resources.get(handle).name() : std::string();
    };
    CHECK(map(m.albedoTexture) == "assets/brick/brick_Color.png");
    CHECK(map(m.normalTexture) == "assets/brick/brick_Normal.png");
    CHECK(map(m.roughnessTexture) == "assets/brick/brick_Roughness.png");
    CHECK(map(m.aoTexture) == "assets/brick/brick_AO.png");
    // "normal" contains "orm", the name of a packed occlusion, roughness and metal map.
    CHECK(!m.aoMetallicRoughnessTexture);
    CHECK(!m.metallicTexture);
    CHECK(!m.emissionTexture);
    CHECK(resources.get(m.albedoTexture).usage() == TextureUsage::Color);
    CHECK(resources.get(m.normalTexture).usage() == TextureUsage::Normal);
    CHECK(resources.get(m.roughnessTexture).usage() == TextureUsage::Data);
    // A factor of 1 leaves the map alone to decide. Without a metal map the material is not metal.
    CHECK(m.roughness == 1.0f);
    CHECK(m.metallic == 0.0f);

    CHECK(loadMaterialFromFolder("assets/brick", resources) == brick);
    CHECK(loadMaterialFromFolder((root / "assets/brick").string(), resources) == brick);
    CHECK(resources.countOfType<MaterialAsset>() == 1);
    CHECK(resources.countOfType<TextureAsset>() == 4);
    CHECK(!loadMaterialFromFolder("assets/none", resources));
    CHECK(countInLog("Material folder not found: 'assets/none'") == 1);
}

TEST("the last word in a name says which map an image is, in each style that such sets are named in, and the log names the images left out") {
    struct Image {
        const char*       name;
        MaterialMapMember map = nullptr;  // Null for an image that is left out.
    };
    struct Set {
        std::string        folder;
        std::vector<Image> images;
    };
    const std::vector<Set> sets = {
        {"assets/rough_wood", {
            {"rough_wood_arm_1k.png",    &MaterialAsset::aoMetallicRoughnessTexture},
            {"rough_wood_diff_1k.png",   &MaterialAsset::albedoTexture},
            {"rough_wood_disp_1k.png"},
            {"rough_wood_nor_dx_1k.png"},
            {"rough_wood_nor_gl_1k.png", &MaterialAsset::normalTexture},
            {"rough_wood_rough_1k.png"},
        }},
        {"assets/Metal01", {
            {"Metal01.png"},
            {"Metal01_1K-PNG_Color.png",     &MaterialAsset::albedoTexture},
            {"Metal01_1K-PNG_Displacement.png"},
            {"Metal01_1K-PNG_Metalness.png", &MaterialAsset::metallicTexture},
            {"Metal01_1K-PNG_NormalDX.png"},
            {"Metal01_1K-PNG_NormalGL.png",  &MaterialAsset::normalTexture},
            {"Metal01_1K-PNG_Roughness.png", &MaterialAsset::roughnessTexture},
        }},
        {"assets/rusty-metal", {
            {"rusty-metal_albedo.png",     &MaterialAsset::albedoTexture},
            {"rusty-metal_ao.png",         &MaterialAsset::aoTexture},
            {"rusty-metal_height.png"},
            {"rusty-metal_metallic.png",   &MaterialAsset::metallicTexture},
            {"rusty-metal_normal-dx.png"},
            {"rusty-metal_normal-ogl.png", &MaterialAsset::normalTexture},
            {"rusty-metal_roughness.png",  &MaterialAsset::roughnessTexture},
        }},
    };
    const auto root = openCookingProject();
    for (const Set& set : sets) {
        for (const Image& image : set.images) writeImage(root / set.folder / image.name, 4, 2, 3, texels(3));
        ResourceManager resources;
        const MaterialHandle made = loadMaterialFromFolder(set.folder, resources);
        REQUIRE(made);
        REQUIRE(awaitAsyncLoads(resources));
        const MaterialAsset& material = resources.get(made);
        size_t taken = 0;
        for (const Image& image : set.images) {
            CHECK(countInLog(std::string(image.name) + " (") == (image.map ? 0 : 1));
            if (!image.map) continue;
            ++taken;
            const TextureHandle map = material.*image.map;
            REQUIRE(map);
            CHECK(resources.get(map).name() == set.folder + "/" + image.name);
        }
        CHECK(resources.countOfType<TextureAsset>() == taken);
    }
}

TEST("a folder with two sets of maps makes a material of one, and the log names the maps of the other") {
    const auto root = openCookingProject();
    const char* const names[] = {"lamp_arm.png", "lamp_diff.png", "lamp_glass_arm.png", "lamp_glass_diff.png",
                                 "lamp_glass_nor_gl.png", "lamp_nor_gl.png"};
    for (const char* name : names) writeImage(root / "assets/lamp" / name, 4, 2, 3, texels(3));
    ResourceManager resources;
    const MaterialHandle lamp = loadMaterialFromFolder("assets/lamp", resources);
    REQUIRE(lamp);
    REQUIRE(awaitAsyncLoads(resources));
    const MaterialAsset& material = resources.get(lamp);
    REQUIRE(material.albedoTexture);
    REQUIRE(material.normalTexture);
    REQUIRE(material.aoMetallicRoughnessTexture);
    CHECK(resources.get(material.albedoTexture).name() == "assets/lamp/lamp_diff.png");
    CHECK(resources.get(material.normalTexture).name() == "assets/lamp/lamp_nor_gl.png");
    CHECK(resources.get(material.aoMetallicRoughnessTexture).name() == "assets/lamp/lamp_arm.png");
    for (const char* other : {"lamp_glass_arm.png", "lamp_glass_diff.png", "lamp_glass_nor_gl.png"}) {
        CHECK(countInLog(std::string(other) + " (another image has its map)") == 1);
    }
}

TEST("a folder without an image named for a map makes no material, and the log says why") {
    const auto root = openCookingProject();
    for (const char* name : {"beach.png", "wall_normal_dx.png"}) {
        writeImage(root / "assets/photos" / name, 4, 2, 3, texels(3));
    }
    ResourceManager resources;
    CHECK(!loadMaterialFromFolder("assets/photos", resources));
    CHECK(resources.countOfType<MaterialAsset>() == 0);
    CHECK(countInLog("No image in 'assets/photos' is named for a map") == 1);
    CHECK(countInLog("beach.png (its name says no map)") == 1);
    CHECK(countInLog("wall_normal_dx.png (a normal map for DirectX") == 1);
}

TEST("a wav imports at its own rate and channels, sample for sample, and one that does not decode adds nothing") {
    const auto root = openCookingProject();
    std::vector<int16_t> samples(2 * 300);
    for (size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<int16_t>((i % 2 ? -1 : 1) * static_cast<int>(i * 37 % 20000));
    }
    writeWav(root / "assets/chime.wav", 22050, 2, samples);
    writeText(root / "assets/noise.wav", "RIFF but not really");

    ResourceManager resources;
    const AudioClipHandle chime = loadAsset<AudioClipAsset>("assets/chime.wav", resources);
    REQUIRE(chime);
    const AudioClipAsset& clip = resources.get(chime);
    CHECK(clip.name() == "assets/chime.wav");
    CHECK(clip.sampleRate() == 22050);
    CHECK(clip.channels() == 2);
    CHECK(clip.samples() == samples);

    CHECK(!loadAsset<AudioClipAsset>("assets/noise.wav", resources));
    CHECK(!loadAsset<AudioClipAsset>("assets/missing.wav", resources));
    CHECK(resources.countOfType<AudioClipAsset>() == 1);
    CHECK(countInLog("assets/missing.wav is not there to cook") == 1);
    CHECK(countInLog("was not made from its file") == 2);
}

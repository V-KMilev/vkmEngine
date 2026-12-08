// A texture is filed by its name and by the use it was read for.

#include <cstdint>
#include <string>
#include <vector>

#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using Vkm::Test::countInLog;

namespace {

TextureAsset texel(TextureInternalFormat format, uint8_t value, std::string pairedNormal = {}) {
    TextureAsset texture;
    texture.params.width          = 1;
    texture.params.height         = 1;
    texture.params.internalFormat = format;
    texture.pixelData.assign(static_cast<size_t>(textureLevelBytes(texture.params, 0)), value);
    texture.pairedNormal = std::move(pairedNormal);
    return texture;
}

const TextureUse COLOR{TextureUsage::Color, {}};
const TextureUse DATA{TextureUsage::Data, {}};
const TextureUse NORMAL{TextureUsage::Normal, {}};
const TextureUse PAIRED{TextureUsage::Data, "bumps.png"};

} // namespace

TEST("a texture is filed by its name and its use: one name read two ways is two textures, each found by both") {
    ResourceManager resources;
    const TextureHandle color  = resources.add(texel(TextureInternalFormat::SRGBA8, 1), "rock.png");
    const TextureHandle data   = resources.add(texel(TextureInternalFormat::RGBA8, 2), "rock.png");
    const TextureHandle normal = resources.add(texel(TextureInternalFormat::RG8, 3), "rock.png");
    const TextureHandle paired = resources.add(
        texel(TextureInternalFormat::RGBA8, 4, "bumps.png"),
        "rock.png"
    );
    CHECK(resources.countOfType<TextureAsset>() == 4u);
    CHECK(color != data);
    CHECK(data != paired);
    CHECK(resources.get(paired).use() == PAIRED);
    CHECK(resources.findTexture("rock.png", COLOR) == color);
    CHECK(resources.findTexture("rock.png", DATA) == data);
    CHECK(resources.findTexture("rock.png", NORMAL) == normal);
    CHECK(resources.findTexture("rock.png", PAIRED) == paired);
    CHECK(!resources.findTexture("rock.png", TextureUse{TextureUsage::Data, "other.png"}));
    // The name alone finds the one read as color.
    CHECK(resources.findByName<TextureAsset>("rock.png") == color);

    CHECK(resources.add(texel(TextureInternalFormat::RGBA8, 5), "rock.png") == data);
    CHECK(resources.get(data).pixelData[0] == 5);
    CHECK(resources.get(color).pixelData[0] == 1);
    CHECK(resources.countOfType<TextureAsset>() == 4u);

    resources.remove(data);
    CHECK(!resources.findTexture("rock.png", DATA));
    CHECK(resources.findTexture("rock.png", COLOR) == color);
    resources.rename(normal, "stone.png");
    CHECK(resources.findTexture("stone.png", NORMAL) == normal);
    CHECK(!resources.findTexture("rock.png", NORMAL));
    CHECK(!resources.findByName<TextureAsset>("stone.png"));
}

TEST("swapping in contents read another way is refused, said, and both are left as they were") {
    ResourceManager resources;
    const TextureHandle rock = resources.add(texel(TextureInternalFormat::SRGBA8, 1), "rock.png");
    const uint64_t version   = resources.get(rock).version();

    // One read as data, and one with its mips baked for a normal map.
    const std::vector<TextureAsset> others = {
        texel(TextureInternalFormat::RGBA8, 2),
        texel(TextureInternalFormat::SRGBA8, 2, "bumps.png"),
    };
    for (TextureAsset other : others) {
        resources.swapValue(rock, other);
        CHECK(resources.get(rock).pixelData[0] == 1);
        CHECK(resources.get(rock).use() == COLOR);
        CHECK(resources.get(rock).version() == version);
        CHECK(other.pixelData[0] == 2);
    }
    CHECK(countInLog("would file it apart from its name") == 2);
    CHECK(resources.findTexture("rock.png", COLOR) == rock);

    TextureAsset same = texel(TextureInternalFormat::SRGBA8, 7);
    resources.swapValue(rock, same);
    CHECK(resources.get(rock).pixelData[0] == 7);
    CHECK(resources.get(rock).version() > version);
    CHECK(resources.findTexture("rock.png", COLOR) == rock);
}

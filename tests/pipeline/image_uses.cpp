// How an image is read follows from where it is used.

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/render/mesh.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/material_file.h"
#include "io/asset/texture_uses.h"
#include "io/scene/scene_load.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {

std::vector<uint8_t> texels(size_t shift = 0) {
    std::vector<uint8_t> out(8 * 8 * 4);
    for (size_t i = 0; i < out.size(); ++i) out[i] = static_cast<uint8_t>(i * 7 + 3 + shift);
    return out;
}

const TextureUse COLOR{TextureUsage::Color, {}};
const TextureUse CUT_OUT{TextureUsage::Color, {}, TextureAlpha::CutOut};
const TextureUse DATA{TextureUsage::Data, {}};
const TextureUse NORMAL{TextureUsage::Normal, {}};

size_t standing(const TextureAsset& texture, uint32_t level) {
    size_t at = 0;
    for (uint32_t above = 0; above < level; ++above) at += textureLevelBytes(texture.params, above);
    const size_t count = textureLevelUnits(texture.params, level);
    size_t stands = 0;
    for (size_t i = 0; i < count; ++i) stands += texture.pixelData[at + i * 4 + 3] >= 128;
    return stands;
}

} // namespace

TEST("one image used as color and as data is two textures, each cooked to a file of its own") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/mask.png", 8, 8, 4, texels());

    ResourceManager resources;
    const TextureHandle color = loadTexture("assets/mask.png", COLOR, resources);
    const TextureHandle data  = loadTexture("assets/mask.png", DATA, resources);
    REQUIRE(color);
    REQUIRE(data);
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(color != data);
    CHECK(resources.countOfType<TextureAsset>() == 2u);
    CHECK(resources.get(color).usage() == TextureUsage::Color);
    CHECK(resources.get(color).isSrgb());
    CHECK(resources.get(data).usage() == TextureUsage::Data);
    CHECK(!resources.get(data).isSrgb());
    CHECK(resources.get(color).name() == resources.get(data).name());
    // The name alone finds the one read as color.
    CHECK(resources.findTexture("assets/mask.png", COLOR) == color);
    CHECK(resources.findTexture("assets/mask.png", DATA) == data);
    CHECK(!resources.findTexture("assets/mask.png", NORMAL));
    CHECK(resources.findByName<TextureAsset>("assets/mask.png") == color);
    CHECK(loadTexture("assets/mask.png", DATA, resources) == data);
    CHECK(loadAsset<TextureAsset>("assets/mask.png", resources) == color);

    const AssetFolder& folder = AssetFolder::project();
    const std::optional<TableRow> colorRow = folder.find("assets/mask.png", "Color");
    const std::optional<TableRow> dataRow  = folder.find("assets/mask.png", "Data");
    REQUIRE(colorRow);
    REQUIRE(dataRow);
    CHECK(colorRow->cooked != dataRow->cooked);
    CHECK(fs::exists(folder.cookedFile(colorRow->cooked)));
    CHECK(fs::exists(folder.cookedFile(dataRow->cooked)));
}

TEST("an image saved again is stale under every use it was cooked for, whichever of them is cooked first") {
    const fs::path root = openCookingProject();
    const fs::path mask = root / "assets/mask.png";
    writeImage(mask, 8, 8, 4, texels(0));
    AssetFolder& folder = AssetFolder::project();
    const auto rowOf = [&](const char* name, const TextureUse& use) {
        const std::optional<TableRow> row = folder.find(name, use.spelled());
        REQUIRE(row);
        return *row;
    };
    const TextureUse uses[] = {COLOR, CUT_OUT, DATA};
    for (const TextureUse& use : uses) REQUIRE(Cook::cookAsset(folder, AssetType::Texture, "assets/mask.png", use));

    // Only one use is cooked again, so the others still have the old picture.
    saveAgain(mask, [&] { writeImage(mask, 8, 8, 4, texels(50)); });
    REQUIRE(Cook::cookAsset(folder, AssetType::Texture, "assets/mask.png", COLOR));
    CHECK(folder.isCurrent(rowOf("assets/mask.png", COLOR)));
    CHECK(!folder.isCurrent(rowOf("assets/mask.png", CUT_OUT)));
    CHECK(!folder.isCurrent(rowOf("assets/mask.png", DATA)));
    // The next session reads the saved table.
    folder.open();
    CHECK(folder.isCurrent(rowOf("assets/mask.png", COLOR)));
    CHECK(!folder.isCurrent(rowOf("assets/mask.png", DATA)));

    // After a load each use has the same cooked file as a second image that always had the new picture.
    ResourceManager resources;
    for (const TextureUse& use : uses) REQUIRE(loadTexture("assets/mask.png", use, resources));
    REQUIRE(awaitAsyncLoads(resources));
    writeImage(root / "assets/twin.png", 8, 8, 4, texels(50));
    for (const TextureUse& use : uses) {
        REQUIRE(Cook::cookAsset(folder, AssetType::Texture, "assets/twin.png", use));
        CHECK(rowOf("assets/mask.png", use).cooked == rowOf("assets/twin.png", use).cooked);
    }
}

TEST("a material's metallic-roughness map is read paired with its normal map, as its row says, and its other maps by their slots") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/bumps.png", 8, 8, 3, std::vector<uint8_t>(192, 128));
    writeImage(root / "assets/rough.png", 8, 8, 3, std::vector<uint8_t>(192, 90));
    writeImage(root / "assets/paint.png", 8, 8, 4, texels());
    writeText(
        root / "assets/rusty.material",
        R"({"textures": {"albedo": "assets/paint.png", "normal": "assets/bumps.png", "metallicRoughness": "assets/rough.png"}})"
    );

    ResourceManager resources;
    const MaterialHandle rusty = loadAsset<MaterialAsset>("assets/rusty.material", resources);
    REQUIRE(rusty);
    REQUIRE(awaitAsyncLoads(resources));
    const MaterialAsset& m = resources.get(rusty);
    REQUIRE(resources.isAlive(m.metallicRoughnessTexture));
    REQUIRE(resources.isAlive(m.normalTexture));
    REQUIRE(resources.isAlive(m.albedoTexture));
    const TextureUse paired{TextureUsage::Data, "assets/bumps.png"};
    CHECK(resources.get(m.metallicRoughnessTexture).use() == paired);
    CHECK(resources.get(m.metallicRoughnessTexture).use().spelled() == "Data+assets/bumps.png");
    CHECK(resources.get(m.normalTexture).use() == NORMAL);
    CHECK(resources.get(m.albedoTexture).use() == COLOR);
    CHECK(resources.findTexture("assets/rough.png", paired) == m.metallicRoughnessTexture);
    CHECK(!resources.findByName<TextureAsset>("assets/rough.png"));

    CHECK(materialMapUse(&MaterialAsset::metallicRoughnessTexture, m, resources) == paired);
    CHECK(materialMapUse(&MaterialAsset::normalTexture, m, resources) == NORMAL);
    const json document = materialToJson(m, resources);
    for (const auto& [name, use] : materialMaps(document)) {
        if (name == "assets/rough.png") CHECK(use == paired);
        if (name == "assets/bumps.png") CHECK(use == NORMAL);
        if (name == "assets/paint.png") CHECK(use == COLOR);
    }

    // Its cook read both pictures, so a change to the normal map cooks it again. The settings of the normal map do not affect it.
    AssetFolder& folder = AssetFolder::project();
    const std::optional<TableRow> row = folder.find("assets/rough.png", paired.spelled());
    REQUIRE(row);
    CHECK(std::count(row->inputs.begin(), row->inputs.end(), "assets/bumps.png") == 1);
    CHECK(std::count(row->inputs.begin(), row->inputs.end(), "assets/rough.png.import") == 1);
    CHECK(std::count(row->inputs.begin(), row->inputs.end(), "assets/bumps.png.import") == 0);
    CHECK(folder.isCurrent(*row));
    saveAgain(root / "assets/bumps.png", [&] {
        writeImage(root / "assets/bumps.png", 8, 8, 3, std::vector<uint8_t>(192, 140));
    });
    CHECK(!folder.isCurrent(*row));
    // A cook of the normal map alone does not cook the pair.
    REQUIRE(Cook::cookAsset(folder, AssetType::Texture, "assets/bumps.png", NORMAL));
    CHECK(!folder.isCurrent(*row));
    REQUIRE(Cook::cookAsset(folder, AssetType::Texture, "assets/rough.png", paired));
    const std::optional<TableRow> again = folder.find("assets/rough.png", paired.spelled());
    REQUIRE(again);
    CHECK(again->cooked != row->cooked);
    CHECK(folder.isCurrent(*again));

    TextureUse read;
    CHECK(TextureUse::fromSpelling(paired.spelled(), read));
    CHECK(read == paired);
    CHECK(TextureUse::fromSpelling("Normal", read));
    CHECK(read == NORMAL);
    CHECK(!TextureUse::fromSpelling("Shiny", read));
    CHECK(read == NORMAL);
}

TEST("an alpha-masked material's albedo is read as a cut-out, its coverage kept at range, and a blended one's as its alpha averages") {
    // Cells of two texels, one in three of them opaque. Uncompressed, so the test can read every level.
    const fs::path root = openCookingProject();
    std::vector<uint8_t> leaves;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const bool opaque = (x / 2 + y / 2) % 3 == 0;
            leaves.insert(leaves.end(), {90, 160, 60, uint8_t(opaque ? 255 : 0)});
        }
    }
    writeImage(root / "assets/leaves.png", 32, 32, 4, leaves);
    writeText(root / "assets/leaves.png.import", R"({"compress": false})");
    writeText(root / "assets/hedge.material", R"({"type": "AlphaMask", "textures": {"albedo": "assets/leaves.png"}})");
    writeText(root / "assets/veil.material", R"({"type": "Transparent", "textures": {"albedo": "assets/leaves.png"}})");

    ResourceManager resources;
    const MaterialHandle hedge = loadAsset<MaterialAsset>("assets/hedge.material", resources);
    const MaterialHandle veil  = loadAsset<MaterialAsset>("assets/veil.material", resources);
    REQUIRE(hedge);
    REQUIRE(veil);
    REQUIRE(awaitAsyncLoads(resources));
    const TextureHandle cut     = resources.get(hedge).albedoTexture;
    const TextureHandle blended = resources.get(veil).albedoTexture;
    REQUIRE(resources.isAlive(cut));
    REQUIRE(resources.isAlive(blended));
    CHECK(resources.get(cut).use() == CUT_OUT);
    CHECK(resources.get(cut).use().spelled() == "Color/CutOut");
    CHECK(resources.get(blended).use() == COLOR);
    CHECK(cut != blended);
    CHECK(resources.findByName<TextureAsset>("assets/leaves.png") == blended);

    const TextureAsset& kept    = resources.get(cut);
    const TextureAsset& thinned = resources.get(blended);
    REQUIRE(kept.params.internalFormat == TextureInternalFormat::SRGBA8);
    REQUIRE(kept.params.mipLevels == 6);
    // A texel two levels down covers 16.
    const size_t top = standing(kept, 0);
    CHECK(standing(kept, 2) >= (top + 15) / 16);
    CHECK(standing(thinned, 2) * 16 < top / 2);

    CHECK(materialMapUse(&MaterialAsset::albedoTexture, resources.get(hedge), resources) == CUT_OUT);
    CHECK(materialMapUse(&MaterialAsset::albedoTexture, resources.get(veil), resources) == COLOR);
    CHECK(materialMapUse(&MaterialAsset::emissionTexture, resources.get(hedge), resources) == COLOR);
    for (const auto& [name, use] : materialMaps(materialToJson(resources.get(hedge), resources))) {
        if (name == "assets/leaves.png") CHECK(use == CUT_OUT);
    }
    TextureUse read;
    CHECK(TextureUse::fromSpelling("Color/CutOut", read));
    CHECK(read == CUT_OUT);
    CHECK(!TextureUse::fromSpelling("Color/Sharp", read));
    CHECK(read == CUT_OUT);
}

TEST("a particle sheet is read as its blend says, and its normal map as a normal map, where a scene loads it") {
    CHECK(textureUseOf(ParticleEmitter{}, "texture") == COLOR);
    CHECK(textureUseOf(ParticleEmitter{}, "normalMap") == NORMAL);
    ParticleEmitter haze;
    haze.blend = ParticleBlend::Distortion;
    CHECK(textureUseOf(haze, "texture") == NORMAL);
    CHECK(textureUseOf(Mesh{}, "texture") == COLOR);

    const fs::path root = openCookingProject();
    writeImage(root / "assets/heat.png", 8, 8, 3, std::vector<uint8_t>(192, 128));
    writeImage(root / "assets/smoke.png", 8, 8, 4, texels());
    ResourceManager authored;
    Scene scene;
    ParticleEmitter smoke;
    smoke.texture   = authored.add(TextureAsset{}, "assets/smoke.png");
    smoke.normalMap = authored.add(TextureAsset{}, "assets/heat.png");
    haze.texture    = smoke.normalMap;
    const EntityId puffs = scene.createEntity();
    const EntityId bends = scene.createEntity();
    scene.add(puffs, smoke);
    scene.add(bends, haze);
    const std::string saved = SceneSerializer::saveToString(scene, authored);

    ResourceManager resources;
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
    REQUIRE(awaitAsyncLoads(resources));
    const TextureHandle sheet   = resources.findTexture("assets/smoke.png", COLOR);
    const TextureHandle normals = resources.findTexture("assets/heat.png", NORMAL);
    REQUIRE(sheet);
    REQUIRE(normals);
    CHECK(loaded.get<ParticleEmitter>(puffs).texture == sheet);
    CHECK(loaded.get<ParticleEmitter>(puffs).normalMap == normals);
    CHECK(loaded.get<ParticleEmitter>(bends).texture == normals);
    CHECK(!resources.findByName<TextureAsset>("assets/heat.png"));

    writeText(root / "scenes/smoke.json", saved);
    ResourceManager changedAssets;
    SceneLoad load("scenes/smoke.json", changedAssets);
    Scene changed;
    REQUIRE(load.finish(changed));
    REQUIRE(awaitAsyncLoads(changedAssets));
    const TextureHandle changedNormals = changedAssets.findTexture("assets/heat.png", NORMAL);
    CHECK(changed.get<ParticleEmitter>(bends).texture == changedNormals);
    CHECK(!changedAssets.findByName<TextureAsset>("assets/heat.png"));
    CHECK(!AssetFolder::project().find("assets/heat.png", "Color"));
}

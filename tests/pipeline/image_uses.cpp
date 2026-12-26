// How an image is read follows from where it is used.

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/render/mesh.h"
#include "ecs/scene.h"
#include "import/texture_import.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/material_file.h"
#include "io/asset/texture_uses.h"
#include "io/project/render_settings.h"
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

} // namespace

TEST("an image is a texture of its own for each way that it is read, and each follows the image saved again") {
    const fs::path root = openCookingProject();
    const fs::path mask = root / "assets/mask.png";
    writeImage(mask, 8, 8, 4, texels());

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

    AssetFolder& folder = AssetFolder::project();
    const auto rowOf = [&](const char* name, const TextureUse& use) {
        const std::optional<TableRow> row = folder.find(name, use.spelled());
        REQUIRE(row);
        return *row;
    };
    CHECK(rowOf("assets/mask.png", COLOR).cooked != rowOf("assets/mask.png", DATA).cooked);

    // Only one use is cooked again, so the others still have the old picture, in the next session too.
    REQUIRE(Cook::cookAsset(folder, AssetType::Texture, "assets/mask.png", CUT_OUT));
    saveAgain(mask, [&] { writeImage(mask, 8, 8, 4, texels(50)); });
    REQUIRE(Cook::cookAsset(folder, AssetType::Texture, "assets/mask.png", COLOR));
    for (int session = 0; session < 2; ++session) {
        CHECK(folder.isCurrent(rowOf("assets/mask.png", COLOR)));
        CHECK(!folder.isCurrent(rowOf("assets/mask.png", CUT_OUT)));
        CHECK(!folder.isCurrent(rowOf("assets/mask.png", DATA)));
        folder.saveChanges();
        folder.open();
    }

    // After a load each use has the same cooked file as a second image that always had the new picture.
    writeImage(root / "assets/twin.png", 8, 8, 4, texels(50));
    ResourceManager fresh;
    for (const TextureUse& use : {COLOR, CUT_OUT, DATA}) {
        std::printf("  %s\n", use.spelled().c_str());
        REQUIRE(loadTexture("assets/mask.png", use, fresh));
        REQUIRE(awaitAsyncLoads(fresh));
        REQUIRE(Cook::cookAsset(folder, AssetType::Texture, "assets/twin.png", use));
        CHECK(rowOf("assets/mask.png", use).cooked == rowOf("assets/twin.png", use).cooked);
    }
}

TEST("an image is read as what uses it needs: a material by its slot and its type, a particle by its blend, a grading strip as a table") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/bumps.png", 8, 8, 3, std::vector<uint8_t>(192, 128));
    writeImage(root / "assets/rough.png", 8, 8, 3, std::vector<uint8_t>(192, 90));
    writeImage(root / "assets/combined.png", 8, 8, 3, std::vector<uint8_t>(192, 70));
    writeImage(root / "assets/paint.png", 8, 8, 4, texels());
    // One texel in three stands, so a cut-out's levels differ from a blended image's.
    std::vector<uint8_t> leaves = texels();
    for (size_t i = 3; i < leaves.size(); i += 4) leaves[i] = i % 12 == 3 ? 255 : 0;
    writeImage(root / "assets/leaves.png", 8, 8, 4, leaves);
    writeText(
        root / "assets/rusty.material",
        R"({"textures": {"albedo": "assets/paint.png", "normal": "assets/bumps.png", "metallicRoughness": "assets/rough.png"}})"
    );
    writeText(
        root / "assets/wall.material",
        R"({"textures": {"normal": "assets/bumps.png", "aoMetallicRoughness": "assets/combined.png"}})"
    );
    writeText(root / "assets/hedge.material", R"({"type": "AlphaMask", "textures": {"albedo": "assets/leaves.png"}})");
    writeText(root / "assets/veil.material", R"({"type": "Transparent", "textures": {"albedo": "assets/leaves.png"}})");

    const TextureUse paired{TextureUsage::Data, "assets/bumps.png"};
    struct Map {
        const char*       material;
        MaterialMapMember slot;
        const char*       image;
        TextureUse        use;
    };
    const Map maps[] = {
        {"assets/rusty.material", &MaterialAsset::metallicRoughnessTexture, "assets/rough.png", paired},
        {"assets/wall.material", &MaterialAsset::aoMetallicRoughnessTexture, "assets/combined.png", paired},
        {"assets/rusty.material", &MaterialAsset::normalTexture, "assets/bumps.png", NORMAL},
        {"assets/rusty.material", &MaterialAsset::albedoTexture, "assets/paint.png", COLOR},
        {"assets/hedge.material", &MaterialAsset::albedoTexture, "assets/leaves.png", CUT_OUT},
        {"assets/veil.material", &MaterialAsset::albedoTexture, "assets/leaves.png", COLOR},
    };
    ResourceManager resources;
    for (const Map& map : maps) REQUIRE(loadAsset<MaterialAsset>(map.material, resources));
    REQUIRE(awaitAsyncLoads(resources));
    for (const Map& map : maps) {
        std::printf("  %s: %s\n", map.material, map.image);
        const MaterialAsset& material = resources.get(resources.findByName<MaterialAsset>(map.material));
        const TextureHandle texture   = material.*map.slot;
        REQUIRE(resources.isAlive(texture));
        CHECK(resources.get(texture).use() == map.use);
        CHECK(resources.findTexture(map.image, map.use) == texture);
        CHECK(materialMapUse(map.slot, material, resources) == map.use);
        const auto named = materialMaps(materialToJson(material, resources));
        CHECK(std::count(named.begin(), named.end(), std::pair(std::string(map.image), map.use)) == 1);
    }
    CHECK(!resources.findByName<TextureAsset>("assets/rough.png"));
    CHECK(resources.get(resources.findTexture("assets/leaves.png", CUT_OUT)).pixelData
          != resources.get(resources.findTexture("assets/leaves.png", COLOR)).pixelData);

    for (const auto& [spelled, use] : {std::pair{"Data+assets/bumps.png", paired}, std::pair{"Normal", NORMAL},
                                       std::pair{"Color/CutOut", CUT_OUT}}) {
        TextureUse read;
        CHECK(use.spelled() == spelled);
        CHECK(TextureUse::fromSpelling(spelled, read));
        CHECK(read == use);
    }
    for (const char* unknown : {"Shiny", "Color/Sharp"}) {
        TextureUse read = NORMAL;
        CHECK(!TextureUse::fromSpelling(unknown, read));
        CHECK(read == NORMAL);
    }

    // The cook of a pair read both pictures, so a change to the normal map cooks it again. The settings of the normal map do not affect it.
    AssetFolder& folder = AssetFolder::project();
    const std::optional<TableRow> row = folder.find("assets/rough.png", paired.spelled());
    REQUIRE(row);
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

    // Read for a grade, an image keeps each texel and has no smaller levels. The settings beside it are for its other uses.
    const TextureUse grade = textureUseOf(RenderSettings{}, "gradingLut");
    std::vector<uint8_t> strip(16 * 4 * 3);
    for (size_t i = 0; i < strip.size(); ++i) strip[i] = static_cast<uint8_t>(i * 37);
    writeImage(root / "assets/strip.png", 16, 4, 3, strip);
    writeText(root / AssetName::settingsOf("assets/strip.png"), R"({"wrap": "clamp"})");
    TextureAsset texels;
    REQUIRE(decodeTextureFile((root / "assets/strip.png").string(), grade.usage, texels).empty());
    const TextureHandle graded  = loadTexture("assets/strip.png", grade, resources);
    const TextureHandle painted = loadTexture("assets/strip.png", COLOR, resources);
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(resources.get(graded).use() == grade);
    CHECK(resources.get(graded).params.mipLevels == 1);
    CHECK(resources.get(graded).pixelData == texels.pixelData);
    CHECK(resources.get(painted).params.mipLevels > 1);

    // A particle's sheet is a normal map where its blend bends what is behind it, however its scene is loaded.
    ResourceManager authored;
    Scene scene;
    ParticleEmitter smoke;
    ParticleEmitter haze;
    smoke.texture   = authored.add(TextureAsset{}, "assets/paint.png");
    smoke.normalMap = authored.add(TextureAsset{}, "assets/bumps.png");
    haze.texture    = smoke.normalMap;
    haze.blend      = ParticleBlend::Distortion;
    const EntityId puffs = scene.createEntity();
    const EntityId bends = scene.createEntity();
    scene.add(puffs, smoke);
    scene.add(bends, haze);
    REQUIRE(SceneSerializer::save(scene, authored, (root / "scenes/smoke.json").string()));
    CHECK(textureUseOf(Mesh{}, "texture") == COLOR);
    const auto readsRight = [&](const Scene& loaded, ResourceManager& held) {
        REQUIRE(awaitAsyncLoads(held));
        const TextureHandle normals = held.findTexture("assets/bumps.png", NORMAL);
        REQUIRE(normals);
        CHECK(loaded.get<ParticleEmitter>(puffs).texture == held.findTexture("assets/paint.png", COLOR));
        CHECK(loaded.get<ParticleEmitter>(puffs).normalMap == normals);
        CHECK(loaded.get<ParticleEmitter>(bends).texture == normals);
        CHECK(!held.findByName<TextureAsset>("assets/bumps.png"));
    };
    ResourceManager opened;
    Scene inEditor;
    REQUIRE(SceneSerializer::loadFromString(readText(root / "scenes/smoke.json"), inEditor, opened));
    readsRight(inEditor, opened);
    ResourceManager changed;
    SceneLoad load("scenes/smoke.json", changed);
    Scene inGame;
    REQUIRE(load.finish(inGame));
    readsRight(inGame, changed);
    CHECK(!folder.find("assets/bumps.png", "Color"));
}

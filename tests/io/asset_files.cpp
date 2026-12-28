// The material and terrain files that the editor writes into a project.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include "debug/error/engine_error_log.h"
#include "ecs/component/render/lod.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/asset/engine_assets.h"
#include "io/asset/material_file.h"
#include "io/asset/terrain_file.h"
#include "io/project/roots.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/fields.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {

TerrainAsset flatGround() {
    TerrainAsset ground;
    ground.resolution = TerrainAsset::MIN_RESOLUTION;
    ground.size       = 20.0f;
    ground.heights.assign(ground.resolution * ground.resolution, 0.0f);
    ground.weights.assign(ground.heights.size() * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    for (size_t i = 0; i < ground.heights.size(); ++i) ground.heights[i] = 0.01f * static_cast<float>(i % 97);
    return ground;
}

} // namespace

TEST("a material and a terrain load with what they name, and a shipped game loads them from their cooked files") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/red.png", 1, 1, 4, {255, 0, 0, 255});
    // With two keys and a choice that this build does not have.
    writeText(root / "assets/paint.material", R"({"roughness": 0.25, "type": "Glas", "water": "Body", "textures": {"albedo": "assets/red.png", "normal": "", "glow": ""}})");
    // The engine's sphere as a plant's mesh, with a detail level that its settings ask for.
    fs::copy_file(Roots::engineRoot() / EngineShapes::SPHERE, root / "assets/bush.glb");
    writeText(root / "assets/bush.glb.import", R"({"lods": {"mesh0": [0.5]}})");
    const std::string bush = "assets/bush.glb:mesh0";

    // Written from loaded assets, then read with none of them loaded.
    ResourceManager  authored;
    TerrainAsset ground = flatGround();
    TerrainFoliage   bushes;
    TerrainPlantPart part;
    ground.layers[0] = authored.add(MaterialAsset{}, "assets/paint.material");
    part.mesh        = authored.add(MeshAsset{}, bush);
    part.material    = ground.layers[0];
    bushes.parts.push_back(part);
    ground.foliage.push_back(bushes);
    REQUIRE(TerrainFile::write(root / "assets/ground.terrain", ground, authored));

    {
        ResourceManager resources;
        const TerrainHandle read = loadAsset<TerrainAsset>("assets/ground.terrain", resources);
        REQUIRE(read);
        const MaterialHandle paint = resources.findByName<MaterialAsset>("assets/paint.material");
        REQUIRE(paint);
        CHECK(resources.get(read).layers[0] == paint);
        CHECK(resources.get(read).heights == ground.heights);
        CHECK(resources.get(read).foliage[0].parts[0].mesh == resources.findByName<MeshAsset>(bush));
        CHECK(resources.get(read).foliage[0].parts[0].material == paint);
        CHECK(static_cast<bool>(resources.findByName<MeshAsset>(LOD::levelName(bush, 1))));
        CHECK(resources.get(paint).albedoTexture == resources.findByName<TextureAsset>("assets/red.png"));
        CHECK(!resources.get(paint).normalTexture);
        CHECK(resources.get(paint).roughness == 0.25f);
        CHECK(countInLog("unresolved") == 0);
        CHECK(countInLog("Material 'assets/paint.material': its 'water'") == 1);
        CHECK(countInLog("Material 'assets/paint.material': its 'textures.glow'") == 1);
        CHECK(countInLog("schema drift") == 2);
        CHECK(countInLog("assets/paint.material: 'type' has no choice called 'Glas'") == 1);
        REQUIRE(awaitAsyncLoads(resources));
    }

    const AssetFolder& folder = AssetFolder::project();
    for (const auto& [name, kind] : {std::pair{std::string("assets/paint.material"), AssetType::Material},
                                     std::pair{std::string("assets/ground.terrain"), AssetType::Terrain}}) {
        const std::optional<TableRow> row = folder.find(name, "");
        REQUIRE(row);
        CHECK(row->kind == kind);
        const fs::path cooked = folder.cookedFile(row->cooked);
        CHECK(AssetCook::isCookedCurrent(kind, cooked));
        const AssetType other = kind == AssetType::Material ? AssetType::Terrain : AssetType::Material;
        CHECK(!AssetCook::isCookedCurrent(other, cooked));
    }

    // A game has the cooked files and none of the editor's.
    fs::remove(root / "assets/paint.material");
    fs::remove(root / "assets/ground.terrain");
    openAsRuntime();
    ResourceManager game;
    const TerrainHandle shipped = loadAsset<TerrainAsset>("assets/ground.terrain", game);
    REQUIRE(shipped);
    CHECK(game.get(shipped).heights == ground.heights);
    CHECK(game.get(game.findByName<MaterialAsset>("assets/paint.material")).roughness == 0.25f);
    REQUIRE(awaitAsyncLoads(game));
}

TEST("a terrain file keeps its heights, paint, layers and plants, and a damaged one is refused") {
    ResourceManager resources;
    const MaterialHandle grass = resources.add(MaterialAsset{}, "test:grass");
    const MaterialHandle rock  = resources.add(MaterialAsset{}, "test:rock");
    const MaterialHandle leaf  = resources.add(MaterialAsset{}, "test:leaf");
    const MeshHandle bush = resources.add(engineShape(EngineShapes::CUBE), "test:bush");

    TerrainAsset terrain = flat(65, 50.0f);
    for (size_t v = 0; v < terrain.heights.size(); ++v) terrain.heights[v] = std::sin(
        0.37f * static_cast<float>(v)
    );
    for (size_t s = 0; s < terrain.weights.size(); ++s) terrain.weights[s] = static_cast<uint8_t>(s * 7);
    terrain.layers[0]   = grass;
    terrain.layers[2]   = rock;
    terrain.layerTiling = {3.0f, 4.0f, 5.0f, 6.0f};
    constexpr uint8_t PARTS = 12;
    TerrainFoliage plants;
    for (int p = 0; p < PARTS; ++p) {
        plants.parts.push_back({bush, leaf, glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f * static_cast<float>(p), 0.0f))});
    }
    plants.density.assign(65 * 65, 0);
    for (size_t v = 0; v < plants.density.size(); v += 3) plants.density[v] = 200;
    plants.perSquareMeter = 2.5f;
    plants.minScale       = 0.5f;
    plants.maxScale       = 1.5f;
    plants.maxDistance    = 40.0f;
    plants.seed           = 7;
    plants.castShadows    = true;
    terrain.foliage.push_back(plants);

    const std::filesystem::path path = scratch() / "hills.terrain";
    REQUIRE(TerrainFile::write(path, terrain, resources));
    TerrainFile::Body body = TerrainFile::readBody(path);
    REQUIRE(body.error.empty());
    TerrainFile::Decoded decoded = TerrainFile::decode(body.bytes.data(), body.bytes.size());
    REQUIRE(decoded.error.empty());
    TerrainAsset& read = decoded.terrain;
    TerrainFile::resolve(read, decoded.names, resources);

    CHECK(read.resolution == 65);
    CHECK(read.size == 50.0f);
    CHECK(read.heights == terrain.heights);
    CHECK(read.weights == terrain.weights);
    CHECK(read.layers[0] == grass);
    CHECK(!read.layers[1]);
    CHECK(read.layers[2] == rock);
    CHECK(read.layerTiling == terrain.layerTiling);
    REQUIRE(read.foliage.size() == 1);
    const TerrainFoliage& kept = read.foliage[0];
    REQUIRE(kept.parts.size() == PARTS);
    for (size_t p = 0; p < PARTS; ++p) {
        CHECK(kept.parts[p].mesh == bush);
        CHECK(kept.parts[p].material == leaf);
        CHECK(kept.parts[p].local == plants.parts[p].local);
    }
    CHECK(kept.density == plants.density);
    CHECK(kept.perSquareMeter == 2.5f);
    CHECK(kept.minScale == 0.5f);
    CHECK(kept.maxScale == 1.5f);
    CHECK(kept.maxDistance == 40.0f);
    CHECK(kept.seed == 7u);
    CHECK(kept.castShadows);

    // 33 and 1025 vertices a side are the bounds, and only 2^n + 1 between them.
    for (const uint32_t side : {17u, 64u, 66u, 2049u}) {
        const std::vector<uint8_t> odd     = TerrainFile::encode(flat(side, 50.0f), resources);
        const TerrainFile::Decoded refused = TerrainFile::decode(odd.data(), odd.size());
        CHECK(!refused.error.empty());
        CHECK(refused.terrain.heights.empty());
    }
    for (const uint32_t side : {33u, 1025u}) {
        const std::vector<uint8_t> bound = TerrainFile::encode(flat(side, 50.0f), resources);
        CHECK(TerrainFile::decode(bound.data(), bound.size()).error.empty());
    }
    // Cut short, or with a byte too many, it is refused too.
    for (size_t cut = 0; cut < body.bytes.size(); cut += body.bytes.size() / 50 + 1) {
        CHECK(!TerrainFile::decode(body.bytes.data(), cut).error.empty());
    }
    CHECK(!TerrainFile::decode(body.bytes.data(), body.bytes.size() - 1).error.empty());
    std::vector<uint8_t> longer = body.bytes;
    longer.push_back(0);
    CHECK(!TerrainFile::decode(longer.data(), longer.size()).error.empty());

    // The count of a plant's parts stands right before the first one's mesh name.
    const std::string name    = "test:bush";
    std::vector<uint8_t> said = {PARTS, 0, 0, 0, static_cast<uint8_t>(name.size()), 0, 0, 0};
    for (const char c : name) said.push_back(static_cast<uint8_t>(c));
    const auto count = std::search(body.bytes.begin(), body.bytes.end(), said.begin(), said.end());
    REQUIRE(count != body.bytes.end());
    std::fill(count, count + 4, uint8_t{0xff});
    const std::string why = TerrainFile::decode(body.bytes.data(), body.bytes.size()).error;
    CHECK(why.find("more parts than its file holds") != std::string::npos);

    // Another version, which follows the magic number, and another magic number.
    const std::string bytes = readText(path);
    for (const uint32_t version : {TerrainFile::VERSION + 1, TerrainFile::VERSION - 1}) {
        std::string other = bytes;
        std::memcpy(other.data() + sizeof(TerrainFile::MAGIC), &version, sizeof(version));
        writeText(path, other);
        CHECK(!TerrainFile::readBody(path).error.empty());
    }
    writeText(path, "X" + bytes.substr(1));
    CHECK(!TerrainFile::readBody(path).error.empty());
}

TEST("a material keeps the name of a map that was not found when it is saved, until another map is set") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/wall.material", R"({"textures": {"normal": "assets/not-there.png"}})");
    ResourceManager resources;
    const MaterialHandle wall = loadAsset<MaterialAsset>("assets/wall.material", resources);
    REQUIRE(wall);
    CHECK(!resources.get(wall).normalTexture);
    CHECK(drainErrorReports().size() == 1u);

    // What a Save writes over the file.
    const auto saved = [&] {
        REQUIRE(writeMaterialFile(root / "assets/wall.material", materialToJson(resources.get(wall), resources)));
        json document;
        REQUIRE(readMaterialFile(root / "assets/wall.material", document));
        return document.value("textures", json::object()).value("normal", std::string{});
    };
    CHECK(saved() == "assets/not-there.png");
    resources.edit(wall).normalTexture = resources.add(TextureAsset{}, "assets/there.png");
    CHECK(saved() == "assets/there.png");
    resources.edit(wall).normalTexture = {};
    CHECK(saved().empty());
}

TEST("a terrain whose layer, plant mesh and plant material are not found keeps their names, so a save writes them again") {
    ResourceManager authored;
    TerrainAsset terrain = flat(33, 10.0f);
    terrain.layers[2] = authored.add(MaterialAsset{}, "test:rock");
    TerrainFoliage plants;
    plants.parts.push_back({
        authored.add(engineShape(EngineShapes::CUBE), "test:bush"),
        authored.add(MaterialAsset{}, "test:leaf"),
        glm::mat4(1.0f),
    });
    plants.density.assign(33 * 33, 0);
    terrain.foliage.push_back(plants);
    const std::vector<uint8_t> bytes = TerrainFile::encode(terrain, authored);

    const ResourceManager none;
    TerrainFile::Decoded read = TerrainFile::decode(bytes.data(), bytes.size());
    REQUIRE(read.error.empty());
    TerrainFile::resolve(read.terrain, read.names, none);
    CHECK(!read.terrain.layers[2]);
    CHECK(!read.terrain.foliage[0].parts[0].mesh);
    CHECK(!read.terrain.foliage[0].parts[0].material);
    CHECK(TerrainFile::encode(read.terrain, none) == bytes);
}

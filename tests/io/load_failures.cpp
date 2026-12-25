// What failed in a load is reported once and noted in the list that its Loader names.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "base/reflect/enum_names.h"
#include "debug/error/engine_error_log.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/terrain_file.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"
#include "system/script/behavior.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/scratch.h"

namespace FailingLoads {

using namespace Vkm::Engine;

class SoundNamer : public Behavior<SoundNamer> {
    public:
        AssetRef<AudioClipAsset> sound;
        PrefabRef                burst;
};

} // namespace FailingLoads

VKM_BEHAVIOR(::FailingLoads::SoundNamer)
    VKM_F(sound)
    VKM_F(burst)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;

namespace {

std::vector<std::string> sourcesOf(const LoadFailures& failures) {
    std::vector<std::string> sources;
    for (const ErrorReport& failure : failures) sources.push_back(failure.source);
    std::sort(sources.begin(), sources.end());
    return sources;
}

size_t naming(const LoadFailures& failures, const std::string& asset) {
    const auto names = [&](const ErrorReport& failure) {
        return failure.source.find(asset) != std::string::npos;
    };
    return static_cast<size_t>(std::count_if(failures.begin(), failures.end(), names));
}

std::string named(AssetType type, const std::string& name) {
    return std::string(Reflect::enumName(type)) + " '" + name + "'";
}

fs::path cookedFileOf(const std::string& name, const std::string& use = "") {
    const std::optional<TableRow> row = AssetFolder::project().find(name, use);
    REQUIRE(row);
    return AssetFolder::project().cookedFile(row->cooked);
}

} // namespace

TEST("a world's load notes each failure once, by what loaded nothing, whatever named it, and nothing another reported meanwhile") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/wall.material", R"({"textures": {"normal": "assets/gone.png"}})");
    writeText(root / "assets/rough.material", R"({"roughness": "rough"})");
    writeText(root / "scenes/broken.json", R"({"version": 5,
        "environment": {"sky": {"hdrPath": "assets/gone.hdr"}},
        "entities": [
            {"id": 1, "components": {"Mesh": {"mesh": "assets/gone.glb:mesh0", "material": "assets/wall.material"}}},
            {"id": 2, "prefab": "prefabs/gone.json", "components": {"Transform": {}}},
            {"id": 3, "components": {"Mesh": {"material": "assets/rough.material"}}},
            {"id": 4, "components": {"Script": {"behaviors": [
                {"type": "SoundNamer", "properties": {"sound": "assets/gone.wav", "burst": "prefabs/lost.json"}},
                {"type": "SoundNamer", "properties": {"sound": "assets/gone.wav", "burst": "prefabs/lost.json"}}]}}}
        ]})");

    reportError("Elsewhere", "another system", "not the load's");
    ResourceManager resources;
    LoadFailures    failures;
    Scene           world;
    REQUIRE(SceneSerializer::load(world, Loader(resources).notingFailures(failures), "scenes/broken.json"));
    // Four assets that no file serves, a material whose document does not read, and two prefabs that do not open, one placed and one that behaviors name.
    const std::vector<std::string> leftEmpty = {
        "assets/gone.glb:mesh0",
        "assets/gone.png",
        "assets/gone.hdr",
        "assets/gone.wav",
        "assets/rough.material",
        "prefabs/gone.json",
        "prefabs/lost.json",
    };
    // Once, where its load failed, and not again by the asset that named it.
    for (const std::string& left : leftEmpty) CHECK(naming(failures, left) == 1);
    CHECK(failures.size() == leftEmpty.size());
    CHECK(drainErrorReports().size() == failures.size() + 1);
}

TEST("an asset's load notes what it left empty: a file read at once, a body that will not read, a name its terrain holds") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/rock.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    writeText(root / "assets/moss.material", R"({"roughness": 0.75})");
    ResourceManager authored;
    TerrainAsset    ground;
    ground.resolution = TerrainAsset::MIN_RESOLUTION;
    ground.size       = 20.0f;
    ground.heights.assign(ground.resolution * ground.resolution, 0.0f);
    ground.weights.assign(ground.heights.size() * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    ground.layers[0] = authored.add(MaterialAsset{}, "assets/gone.material");
    REQUIRE(TerrainFile::write(root / "assets/ground.terrain", ground, authored));

    ResourceManager resources;
    LoadFailures    unpainted;
    REQUIRE(loadAsset<TerrainAsset>("assets/ground.terrain", Loader(resources).notingFailures(unpainted)));
    const std::string layer = named(AssetType::Material, "assets/gone.material");
    CHECK(sourcesOf(unpainted) == std::vector<std::string>{layer});
    CHECK(countInLog("'assets/ground.terrain' names 1 material(s) or mesh(es) that did not load") == 1);

    REQUIRE(loadAsset<MeshAsset>("assets/rock.obj:mesh0", resources));
    REQUIRE(loadAsset<MaterialAsset>("assets/moss.material", resources));
    REQUIRE(awaitAsyncLoads(resources));
    fs::remove(cookedFileOf("assets/rock.obj:mesh0"));
    writeText(cookedFileOf("assets/moss.material"), "");

    openAsRuntime();
    ResourceManager game;
    LoadFailures    unread;
    const Loader reading = Loader(game).readingNow().notingFailures(unread);
    CHECK(loadAsset<MeshAsset>("assets/rock.obj:mesh0", reading));
    CHECK(!loadAsset<MaterialAsset>("assets/moss.material", reading));
    const std::vector<std::string> left = {
        named(AssetType::Material, "assets/moss.material"),
        named(AssetType::Mesh, "assets/rock.obj:mesh0"),
    };
    CHECK(sourcesOf(unread) == left);
}

TEST("a picture whose cook throws lands empty and said, whatever it throws, so nothing waits on it") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/wall.png", 2, 2, 4, std::vector<uint8_t>(16, 200));
    writeImage(root / "assets/roof.png", 2, 2, 4, std::vector<uint8_t>(16, 100));
    setCooker([](AssetFolder&, AssetType, const std::string& name, const TextureUse&) -> bool {
        if (name.find("wall") != std::string::npos) throw std::runtime_error("a test's cook");
        throw 1;
    });
    ResourceManager resources;
    const TextureHandle wall = loadTexture("assets/wall.png", {}, resources);
    const TextureHandle roof = loadTexture("assets/roof.png", {}, resources);
    REQUIRE(wall);
    REQUIRE(roof);
    CHECK(!awaitAsyncLoads(resources));
    CHECK(!resources.get(wall).loading);
    CHECK(!resources.get(roof).loading);
    CHECK(countInLog("its cooked file does not read (a test's cook)") == 1);
    CHECK(countInLog("texture 'assets/roof.png' (read as Color): its cooked file does not read") == 1);
}

TEST("a missing asset is reported, noted and counted once in its graph, however often asked for, and not once it loads") {
    const fs::path root = openCookingProject();
    ResourceManager resources;
    LoadFailures    failures;
    const Loader loader = Loader(resources).notingFailures(failures);
    for (int ask = 0; ask < 3; ++ask) {
        CHECK(!loadAsset<MaterialAsset>("assets/late.material", loader));
        CHECK(!loadTexture("assets/late.png", {}, loader));
    }
    CHECK(resources.missingAssets() == 2u);
    CHECK(failures.size() == 2u);
    CHECK(drainErrorReports().size() == 2u);

    // Its file comes, as one saved in the editor does, and the next ask cooks it.
    writeText(root / "assets/late.material", R"({"roughness": 0.5})");
    CHECK(loadAsset<MaterialAsset>("assets/late.material", loader));
    CHECK(resources.missingAssets() == 1u);
}

TEST("a texture's read that comes back empty counts as missing, until a read of it comes back whole") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/wall.png", 2, 2, 4, std::vector<uint8_t>(16, 200));
    ResourceManager resources;
    REQUIRE(loadTexture("assets/wall.png", {}, resources));
    REQUIRE(awaitAsyncLoads(resources));
    REQUIRE(resources.missingAssets() == 0u);

    const fs::path cooked   = cookedFileOf("assets/wall.png", TextureUse{}.spelled());
    const std::string bytes = readText(cooked);
    writeText(cooked, "");
    openAsRuntime();
    ResourceManager     game;
    const TextureHandle wall = loadTexture("assets/wall.png", {}, game);
    REQUIRE(wall);
    CHECK(!awaitAsyncLoads(game));
    CHECK(game.missingAssets() == 1u);

    writeText(cooked, bytes);
    REQUIRE(reloadAsset(AssetType::Texture, "assets/wall.png", {}, game));
    // So that the wait takes the read's result, as the load of a world does (WorldAssets::completeUsed).
    game.edit(wall).loading = true;
    CHECK(awaitAsyncLoads(game));
    CHECK(game.missingAssets() == 0u);
}

TEST("in a project never cooked each asset it lacks counts, and its load says nothing, as the host has said it once") {
    openProject("raw");
    openAsRuntime();
    ResourceManager resources;
    for (int ask = 0; ask < 2; ++ask) {
        CHECK(!loadAsset<MaterialAsset>("assets/wall.material", resources));
        CHECK(!loadAsset<MeshAsset>("assets/wall.glb:mesh0", resources));
    }
    CHECK(resources.missingAssets() == 2u);
    CHECK(drainErrorReports().empty());
}

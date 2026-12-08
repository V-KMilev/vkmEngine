// What the editor writes of a project's assets.

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

#include "actions/asset_actions.h"
#include "actions/editor_commands.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/material_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_writes.h"
#include "session/asset/file_import.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;

namespace {

namespace fs = std::filesystem;

std::set<std::string> changed(const ProjectFiles& before, const ProjectFiles& after) {
    std::set<std::string> paths;
    for (const auto& [path, bytes] : after) {
        const auto was = before.find(path);
        if (was == before.end() || was->second != bytes) paths.insert(path);
    }
    for (const auto& [path, bytes] : before) {
        if (after.count(path) == 0) paths.insert(path);
    }
    return paths;
}

std::set<std::string> save(Desk& desk, const fs::path& root) {
    const ProjectFiles before = keptFiles(root);
    desk.state.document.commands.markChanged();
    REQUIRE(runCommand(desk.ec, EditorCommand::Save));
    CHECK(!unsaved(desk.state, desk.ec.frame.project));
    return changed(before, keptFiles(root));
}

} // namespace

TEST("Save writes each material and terrain file the editor made or changed and nothing else, a model's own material never, and its copy to edit as a file of its own") {
    const fs::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    AssetFolder::project().open();
    ResourceManager& resources = desk.resources();

    // The material file here never changes.
    const fs::path tile = root / Roots::Folder::assets / "models" / "tile";
    writeText(tile / "tile.obj",
              "mtllib tile.mtl\nv 0 0 0\nv 1 0 0\nv 0 0 1\nvt 0 0\nvt 1 0\nvt 0 1\nvn 0 1 0\n"
              "usemtl stone\nf 1/1/1 3/3/1 2/2/1\n");
    writeText(tile / "tile.mtl", "newmtl stone\nKd 0.5 0.4 0.3\n");
    FileImport::importFiles({"assets/models/tile/tile.obj"}, desk.state);
    desk.runCook();
    const MaterialHandle stone = resources.findByName<MaterialAsset>("assets/models/tile/tile.obj:mat0");
    REQUIRE(stone);
    const fs::path kept = root / Roots::Folder::assets / "materials" / "kept.material";
    REQUIRE(writeMaterialFile(kept, materialToJson(MaterialAsset{}, resources)));
    REQUIRE(loadAsset<MaterialAsset>("assets/materials/kept.material", resources));

    const MaterialHandle made = createNewMaterial(resources, desk.state);
    REQUIRE(made);
    resources.edit(made).roughness = 0.25f;
    resources.commit(made);
    const TerrainHandle ground = createNewTerrain(resources);
    resources.edit(stone).roughness = 0.75f;
    resources.commit(stone);
    const std::string madeFile   = resources.get(made).name();
    const std::string groundFile = resources.get(ground).name();
    CHECK(madeFile == "assets/materials/Material.material");

    desk.state.document.path = (root / Roots::Folder::scenes / "level.json").string();
    CHECK(save(desk, root) == std::set<std::string>{madeFile, groundFile, "scenes/level.json"});
    nlohmann::json document;
    REQUIRE(readMaterialFile(root / madeFile, document));
    CHECK(document["roughness"] == 0.25);

    resources.edit(ground).heights[0] = 1.0f;
    resources.commit(ground);
    CHECK(save(desk, root) == std::set<std::string>{groundFile});

    // Copied for editing, the model's material becomes a file that Save writes.
    const MaterialHandle copy = copyMaterialToEdit(resources, desk.state, stone);
    REQUIRE(copy);
    const std::string copyFile = resources.get(copy).name();
    CHECK(copyFile == "assets/materials/tile mat0 copy.material");
    CHECK(resources.get(stone).name() == "assets/models/tile/tile.obj:mat0");
    CHECK(save(desk, root) == std::set<std::string>{copyFile});
    REQUIRE(readMaterialFile(root / copyFile, document));
    CHECK(document["roughness"] == 0.75);
}

TEST("a crash copy goes over the last one: a write that fails leaves the older copy, and one of an asset as its file goes") {
    const fs::path root = openProject();
    Bench bench;
    ResourceManager& resources = bench.desk.resources();
    for (const char* name : {"assets/wall.material", "assets/door.material"}) {
        writeText(root / name, R"({"roughness": 0.25})");
    }
    const MaterialHandle wall = loadAsset<MaterialAsset>("assets/wall.material", resources);
    const MaterialHandle door = loadAsset<MaterialAsset>("assets/door.material", resources);
    REQUIRE(wall);
    REQUIRE(door);
    const auto roughen = [&](MaterialHandle material, float roughness) {
        resources.edit(material).roughness = roughness;
        resources.commit(material);
    };
    const fs::path kept = scratch() / "kept";
    const auto allKept = [&] {
        std::map<std::string, uint64_t> unsaved;
        return writeAssetCopies(resources, kept, unsaved).materials;
    };
    roughen(wall, 0.5f);
    roughen(door, 0.5f);
    CHECK(allKept());
    const std::string copy = readText(kept / "assets/wall.material");
    REQUIRE(!copy.empty());
    REQUIRE(fs::exists(kept / "assets/door.material"));

    // JSON cannot hold the name of this map, so the wall cannot be written.
    resources.edit(wall).albedoTexture = resources.add(TextureAsset{}, "assets/caf\xe9.png");
    roughen(wall, 0.75f);
    roughen(door, 0.25f);
    CHECK(!allKept());
    CHECK(readText(kept / "assets/wall.material") == copy);
    CHECK(!fs::exists(kept / "assets/door.material"));
}

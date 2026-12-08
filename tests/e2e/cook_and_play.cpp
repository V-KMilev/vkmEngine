// A project is made, cooked by vkm_cook, and played from its cooked files alone.

#include <cstddef>
#include <cstdint>
#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "cook/cook.h"
#include "cook/package_list.h"
#include "core/clock.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/script/script_component.h"
#include "ecs/scene.h"
#include "host.h"
#include "io/asset/asset_folder.h"
#include "io/asset/engine_assets.h"
#include "io/asset/material_file.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/component_serializer.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/script/module/script_module.h"

#include "e2e/game_project.h"
#include "e2e/hosts.h"
#include "fixture/fixture.h"
#include "harness/art.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

std::map<std::filesystem::path, std::filesystem::file_time_type> cookedFiles() {
    std::map<std::filesystem::path, std::filesystem::file_time_type> files;
    std::error_code ec;
    for (const auto& file : std::filesystem::recursive_directory_iterator(Roots::cooked(), ec)) {
        if (file.path().extension() == ".vkmc") files[file.path()] = file.last_write_time();
    }
    return files;
}

std::filesystem::path cookedFileOf(const std::string& name, const std::string& use = {}) {
    AssetFolder& folder = AssetFolder::project();
    folder.open();
    const std::optional<TableRow> row = folder.find(name, use);
    return row ? folder.cookedFile(row->cooked) : std::filesystem::path();
}

} // namespace

TEST("a project cooked by vkm_cook plays from its table alone as its behaviors say, and what it saves loads back the same") {
    const std::filesystem::path root = openProject("game");
    writeProjectFile("scenes/main.json");
    const std::string crateMesh = copyShape(EngineShapes::CUBE, "crate");
    authorScene("scenes/main.json", {{"Crate", crateMesh, {0.0f, 0.5f, 0.0f}, 2.0f}});
    installModule("game_v1");

    const Ran cook = runProgram(COOK, {root.string()});
    CHECK(cook.exit == 0);

    // As vkm_runtime plays it: no cook is installed, and there is no source art.
    std::error_code ec;
    std::filesystem::remove_all(root / Roots::Folder::assets, ec);
    REQUIRE(!std::filesystem::exists(root / Roots::Folder::assets));
    AssetFolder::project().open();
    ScriptModule module;
    REQUIRE(Vkm::App::bootGameplayModule(module, "playing"));
    Project project = loadProject(root).value_or(Project{});
    Game game;
    game.engine().open(project);
    REQUIRE(Vkm::App::bootPlayedWorld(game.engine(), "play"));
    const EntityId crate = entityNamed(game.scene(), "Crate");
    REQUIRE(crate);

    // The clock is held while a world arrives, so the ticks are counted. A mesh that no collider uses may arrive while they run.
    const auto landed = [&] {
        const MeshAsset* drawn = game.resources().tryGet(game.scene().get<Mesh>(crate).mesh);
        return drawn && !drawn->loading;
    };
    game.run(10000, [&](int) {
        if (game.clock().tick() >= 60 && landed()) game.engine().quit();
    });
    const uint32_t ticks = game.clock().tick();
    CHECK(ticks >= 60u);

    const MeshAsset* mesh = game.resources().tryGet(game.scene().get<Mesh>(crate).mesh);
    REQUIRE(mesh);
    CHECK(mesh->indices.size() == 36u);
    // As the behavior adds it, a tick at a time.
    float x = 0.0f;
    for (uint32_t tick = 0; tick < ticks; ++tick) x += 2.0f * game.clock().fixedStep();
    CHECK(game.scene().get<Transform>(crate).position.x == x);
    const ScriptComponent& script = game.scene().get<ScriptComponent>(crate);
    nlohmann::json written = ComponentSerializer::save(script, game.resources());
    const nlohmann::json& counter = written["behaviors"][0]["properties"];
    CHECK(counter["starts"] == 1);
    CHECK(counter["label"] == "Crate");

    const std::string saved = (root / Roots::Folder::scenes / "saved.json").string();
    REQUIRE(SceneSerializer::save(game.scene(), game.resources(), saved));
    World back;
    REQUIRE(SceneSerializer::load(back.scene, back.resources, saved));
    CHECK(SceneSerializer::saveToString(back.scene, back.resources)
          == SceneSerializer::saveToString(game.scene(), game.resources()));
}

TEST("vkm_cook needs no display, cooks nothing twice, and cooks again the file that changed alone") {
    const std::filesystem::path root = openProject("game");
    writeProjectFile("scenes/main.json");
    const std::string crate = copyShape(EngineShapes::CUBE, "crate");
    const std::string ball  = copyShape(EngineShapes::SPHERE, "ball");
    authorScene("scenes/main.json", {{"Crate", crate, {0.0f, 0.5f, 0.0f}},
                                     {"Ball", ball, {2.0f, 0.5f, 0.0f}}});

    const Ran first = runProgram(COOK, {root.string()});
    CHECK(first.exit == 0);
    // Set back: a coarse file clock can give them the table's time, and a file written since the table's last save is never deleted.
    for (const auto& [file, written] : cookedFiles()) std::filesystem::last_write_time(file, written - std::chrono::hours(1));
    // The mesh and the material of each of the two shapes.
    const auto baked = cookedFiles();
    CHECK(baked.size() == 4u);
    const std::filesystem::path crateFile = cookedFileOf(crate);
    const std::filesystem::path ballFile  = cookedFileOf(ball);
    CHECK(baked.count(crateFile) == 1u);
    CHECK(baked.count(ballFile) == 1u);

    const Ran second = runProgram(COOK, {root.string()});
    CHECK(second.exit == 0);
    CHECK(cookedFiles() == baked);

    // The ball is exported again as another shape, so nothing names its old cooked file.
    copyShape(EngineShapes::CONE, "ball");
    const Ran third = runProgram(COOK, {root.string()});
    CHECK(third.exit == 0);
    const auto rebaked = cookedFiles();
    const std::filesystem::path newBall = cookedFileOf(ball);
    CHECK(rebaked.size() == 4u);
    CHECK(newBall != ballFile);
    CHECK(rebaked.count(newBall) == 1u);
    REQUIRE(rebaked.count(crateFile) == 1u);
    CHECK(rebaked.at(crateFile) == baked.at(crateFile));
}

TEST("a project in a folder named in Cyrillic cooks its texture, its material and its glTF, in the editor and in vkm_cook") {
    // Letters outside Windows' default code page. A narrow fopen opens this path only in a program that asks for UTF-8 (cmake/utf8_code_page.cmake).
    const std::filesystem::path root = openProject(u8"\u043f\u0440\u043e\u0435\u043a\u0442");
    writeProjectFile("scenes/main.json");
    writeImage(root / "assets/wall.png", 2, 2, 4, std::vector<uint8_t>(16, 200));
    const nlohmann::json wall = {{MATERIAL_MAPS_KEY, {{"albedo", "assets/wall.png"}}}};
    REQUIRE(writeMaterialFile(root / "assets/wall.material", wall));
    writeText(root / "assets/rig.gltf", riggedGltf());
    authorScene(
        "scenes/main.json",
        {{"Rig", "assets/rig.gltf:mesh0", {0.0f, 0.0f, 0.0f}, 0.0f, "assets/wall.material"}}
    );

    AssetFolder& folder = AssetFolder::project();
    folder.open();
    CHECK(Cook::cookAsset(folder, AssetType::Texture, "assets/wall.png", {}));
    CHECK(Cook::cookFile(folder, "assets/wall.material"));
    CHECK(Cook::cookFile(folder, "assets/rig.gltf"));

    std::error_code ec;
    std::filesystem::remove_all(Roots::cooked(), ec);
    const Ran cook = runProgram(COOK, {root.string()});
    CHECK(cook.exit == 0);
    const std::vector<std::pair<std::string, std::string>> assets = {
        {"assets/wall.png", "Color"},
        {"assets/wall.material", ""},
        {"assets/rig.gltf:mesh0", ""},
    };
    for (const auto& [name, use] : assets) {
        const std::filesystem::path cooked = cookedFileOf(name, use);
        CHECK(!cooked.empty());
        CHECK(std::filesystem::exists(cooked, ec));
    }
}

TEST("vkm_cook names every scene that fails in one run, exits 1, and writes no package list") {
    const std::filesystem::path root = openProject("game");
    writeProjectFile("scenes/a.json");
    // Each scene names a mesh whose file is not there.
    authorScene("scenes/a.json", {{"Rock", "assets/rock.glb:mesh0", {0.0f, 0.0f, 0.0f}}});
    authorScene("scenes/b.json", {{"Stone", "assets/stone.glb:mesh0", {0.0f, 0.0f, 0.0f}}});

    const Ran ran = runProgram(COOK, {root.string()});
    CHECK(ran.exit == 1);
    CHECK(countIn(ran.output, "a.json' loaded with 1 failure(s)") == 1);
    CHECK(countIn(ran.output, "b.json' loaded with 1 failure(s)") == 1);
    CHECK(!std::filesystem::exists(Cook::packageListFile(AssetFolder::project())));
}

TEST("vkm_cook counts every failure of a world, past the most a session's error list holds") {
    const std::filesystem::path root = openProject("game");
    writeProjectFile("scenes/a.json");
    // Each entity names a mesh of its own whose file is not there.
    const size_t missing = EngineErrorLog::CAPACITY + 1;
    std::vector<Placed> rocks;
    for (size_t i = 0; i < missing; ++i) {
        const std::string rock = "rock" + std::to_string(i);
        rocks.push_back({rock, "assets/" + rock + ".glb:mesh0"});
    }
    authorScene("scenes/a.json", rocks);

    const Ran ran = runProgram(COOK, {root.string()});
    CHECK(ran.exit == 1);
    CHECK(countIn(ran.output, "a.json' loaded with " + std::to_string(missing) + " failure(s)") == 1);
}

TEST("vkm_cook ends and says so where a model names an image that is not UTF-8") {
    const std::filesystem::path root = openProject("game");
    writeProjectFile("scenes/a.json");
    nlohmann::json crate = parseJson(riggedGltf());
    crate["images"].push_back({{"uri", "caf%E9.png"}});
    crate["textures"].push_back({{"source", 0}});
    crate["materials"].push_back({{"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}}}}});
    writeText(root / "assets/crate.gltf", crate.dump());
    const std::string material = "assets/crate.gltf:mat0";
    authorScene("scenes/a.json", {{"Crate", "assets/crate.gltf:mesh0", {0.0f, 0.0f, 0.0f}, 0.0f, material}});

    const Ran ran = runProgram(COOK, {root.string()});
    CHECK(ran.exit == 1);
    CHECK(countIn(ran.output, "which is not UTF-8") == 1);
    CHECK(countIn(ran.output, "a.json' loaded with 1 failure(s)") == 1);
}

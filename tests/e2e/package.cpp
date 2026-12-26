// `vkm package`, run as a user runs it, on a project whose art was cooked.

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "cook/cook.h"
#include "cook/package_list.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/engine_assets.h"
#include "io/asset/material_file.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"

#include "e2e/game_project.h"
#include "e2e/hosts.h"
#include "fixture/fixture.h"
#include "harness/art.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

int filesIn(const std::filesystem::path& folder, const std::string& extension) {
    int count = 0;
    std::error_code ec;
    for (const auto& file : std::filesystem::recursive_directory_iterator(folder, ec)) {
        count += file.path().extension() == extension;
    }
    return count;
}

nlohmann::json readJson(const std::filesystem::path& file) {
    try {
        return parseJson(readText(file));
    } catch (const nlohmann::json::parse_error&) {
        return nullptr;  // The REQUIRE on it fails.
    }
}

void writePicture(const std::filesystem::path& path, uint8_t shade) {
    writeImage(path, 2, 2, 4, std::vector<uint8_t>(16, shade));
}

void authorPrefab(const std::string& path, const std::string& mesh) {
    World author;
    const EntityId root = author.scene.createEntity();
    author.scene.add(root, Transform{});
    Mesh drawn;
    drawn.mesh = author.resources.add(MeshAsset{}, mesh);
    author.scene.add(root, drawn);
    REQUIRE(Prefab::save(author.scene, root, path, author.resources));
}

} // namespace

TEST("vkm package carries the cooked files its scenes and prefabs reach, their table and its own files, and no source, work file or asset it does not reach") {
#if !defined(VKM_TEST_PYTHON)
    skip("no Python was found to run vkm with");
#else
    if (!isPrimaryTree()) skip("vkm drives the engine tree's primary build, and this is another");
    const std::filesystem::path engine = engineDir();
    std::error_code ec;

    const std::filesystem::path root = openProject("art");
    writeProjectFile("scenes/main.json", R"("version": "2.0.0", "icon": "assets/icon.png")");
    writePicture(root / Roots::Folder::assets / "icon.png", 90);
    // The scene reaches the wall's picture through its material. Nothing reaches the stone.
    writePicture(root / Roots::Folder::assets / "art" / "wall.png", 120);
    writePicture(root / Roots::Folder::assets / "art" / "stone.png", 200);
    writeText(root / Roots::Folder::assets / "notes" / "credits.txt", "Stone by nobody.\n");
    REQUIRE(writeMaterialFile(
        root / Roots::Folder::assets / "materials" / "wall.material",
        {{MATERIAL_MAPS_KEY, {{"albedo", "assets/art/wall.png"}}}}
    ));
    const std::string crate = copyShape(EngineShapes::CUBE, "crate");
    const std::string ball  = copyShape(EngineShapes::SPHERE, "ball");
    authorScene(
        "scenes/main.json",
        {{"Crate", crate, {0.0f, 0.5f, 0.0f}, 1.0f, "assets/materials/wall.material"}}
    );
    authorPrefab("prefabs/ball.json", ball);
    installModule("game_v1");

    AssetFolder& folder = AssetFolder::project();
    folder.open();
    REQUIRE(Cook::cookAsset(folder, AssetType::Texture, "assets/art/stone.png", {}));
    folder.saveChanges();
    const std::optional<TableRow> stone = folder.find("assets/art/stone.png", "Color");
    REQUIRE(stone);
    const std::filesystem::path stoneCooked = folder.cookedFile(stone->cooked).lexically_relative(root);

    const Ran packaged = runProgram(VKM_TEST_PYTHON, {(engine / "tools" / "vkm.py").string(), "package",
                                                      root.string(), "--development", "-j", "4"});
    CHECK(packaged.exit == 0);
    if (packaged.exit != 0) std::printf("%s", packaged.output.c_str());

    // dist/<name>-<version>-<platform>, with its symbols in a folder beside it.
    std::filesystem::path game;
    for (const auto& made : std::filesystem::directory_iterator(root / Roots::Folder::dist, ec)) {
        const std::string name = made.path().filename().string();
        if (name.rfind(
            "fixture-2.0.0-",
            0
        ) == 0 && name.find("-symbols") == std::string::npos) game = made.path();
    }
    REQUIRE(!game.empty());
    // The programs' folder is named as the engine's own is, and a file in it says where the rest is.
    const std::filesystem::path programs = game / std::filesystem::path(VKM_TEST_HOST_DIR).filename();
    const nlohmann::json said = readJson(programs / VKM_ENGINE_FILE);
    REQUIRE(said.is_object());
    const auto saidFolder = [&](const char* key) {
        return programs / said.value(key, std::string{});
    };
    const auto inPackage = [&](const std::filesystem::path& file) {
        return game / file.lexically_relative(root);
    };

    // Of the engine's folder, only what its cook listed (Cook::packageListFile).
    const nlohmann::json engineList = readJson(Cook::packageListFile(AssetFolder::engine()));
    REQUIRE(engineList.is_object());
    std::vector<std::filesystem::path> parts = {
        programs / (std::string("fixture") + VKM_TEST_EXECUTABLE_SUFFIX),
        programs / Roots::gameplayModule().filename(),
        game / Project::FILE,
        game / "scenes/main.json",
        game / "prefabs/ball.json",
        game / "assets/icon.png",
        inPackage(folder.tableFile()),
        saidFolder("licenses") / (std::string(VKM_ENGINE_NAME) + ".txt"),
        saidFolder("licenses") / "glfw.txt",
        saidFolder("licenses") / "mikktspace.txt",
    };
    for (const char* listed : {"files", "cook"}) {
        const nlohmann::json files = engineList.value(listed, nlohmann::json::object());
        for (const auto& file : files.items()) parts.push_back(saidFolder("engine") / file.key());
    }
    CHECK(parts.size() > 10);
    for (const std::filesystem::path& part : parts) {
        CHECK(std::filesystem::exists(part));
        if (!std::filesystem::exists(part)) std::printf("  the package has no %s\n", part.string().c_str());
    }

    const nlohmann::json table = readJson(inPackage(folder.tableFile()));
    REQUIRE(table.is_object());
    std::set<std::pair<std::string, std::string>> rows;
    for (const nlohmann::json& row : table.value("assets", nlohmann::json::array())) {
        rows.insert({row.value("name", std::string{}), row.value("use", std::string{})});
        const uint64_t key = std::stoull(row.value("cooked", std::string("0")), nullptr, 16);
        CHECK(std::filesystem::exists(inPackage(folder.cookedFile(key))));
    }
    const std::set<std::pair<std::string, std::string>> reached = {
        {crate, ""},
        {ball, ""},
        {"assets/materials/wall.material", ""},
        {"assets/art/wall.png", "Color"},
    };
    CHECK(rows == reached);
    // No package list and no second table.
    const std::filesystem::path cooked = inPackage(folder.cookedDir());
    const std::filesystem::directory_iterator inCooked(cooked, ec);
    CHECK(filesIn(cooked, ".vkmc") == 4);
    CHECK(std::distance(begin(inCooked), end(inCooked)) == 5);

    // The stone was cooked, so it is the package that leaves it out.
    CHECK(std::filesystem::exists(root / stoneCooked));
    const std::vector<std::filesystem::path> leftOut = {
        stoneCooked,
        "assets/art",
        "assets/notes",
        "assets/materials",
        std::filesystem::path(crate).parent_path(),
        "library",
        Roots::Folder::logs,
    };
    for (const std::filesystem::path& part : leftOut) {
        const bool carried = std::filesystem::exists(game / part);
        CHECK(!carried);
        if (carried) std::printf("  the package carries %s\n", part.string().c_str());
    }
    int copies = 0;
    for (const auto& file : std::filesystem::directory_iterator(programs, ec)) {
        copies += file.path().filename().string().find(".loaded.") != std::string::npos;
    }
    CHECK(copies == 0);
#endif
}

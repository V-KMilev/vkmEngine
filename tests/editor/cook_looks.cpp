// The editor's look at a project's files: what it cooks and reads again, and what a save does not write over.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "actions/asset_actions.h"
#include "actions/create_entity.h"
#include "ecs/component/render/mesh.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_writes.h"
#include "session/asset/editor_cook.h"
#include "session/world_changes.h"
#include "system/async_loader/async_loader_system.h"
#include "system/script/module/script_module.h"
#include "undo/asset_commands.h"
#include "undo/command_stack.h"

#include "editor/desk.h"
#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/gltf.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

Gltf boxes(const std::vector<float>& heights) {
    Gltf gltf;
    json nodes = json::array();
    for (const float height : heights) {
        const int mesh = addMesh(gltf, boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, height, 1.0f}));
        nodes.push_back(gltf.add("nodes", {{"mesh", mesh}}));
    }
    gltf.add("scenes", {{"nodes", nodes}});
    return gltf;
}

std::string naming(const Gltf& gltf, const std::string& buffer) {
    json document = gltf.doc;
    document["buffers"] = {{{"byteLength", gltf.bin.size()}, {"uri", buffer}}};
    return document.dump();
}

std::string hills(int across) {
    std::string text = "vn 0 1 0\nvt 0 0\n";
    for (int z = 0; z <= across; ++z) {
        for (int x = 0; x <= across; ++x) {
            const int height = (x * 7 + z * 13) % 5;
            text += "v " + std::to_string(x) + " " + std::to_string(height) + " " + std::to_string(z) + "\n";
        }
    }
    const auto corner = [&](int x, int z) { return std::to_string(z * (across + 1) + x + 1) + "/1/1"; };
    for (int z = 0; z < across; ++z) {
        for (int x = 0; x < across; ++x) {
            text += "f " + corner(x, z) + " " + corner(x, z + 1) + " " + corner(x + 1, z + 1) + " "
                + corner(x + 1, z) + "\n";
        }
    }
    return text;
}

struct Looks {
    Bench             bench;
    Desk&             desk = bench.desk;
    fs::path          root = openProject();
    AsyncLoaderSystem loader;  ///< Only it takes a reload that nothing waits for.

    Looks() { AssetFolder::project().open(); }

    EditorCook& cook() { return *desk.state.project.cook; }

    void look() {
        cook().look(desk.ec);
        desk.runCook();
    }

    MeshHandle mesh(const std::string& name) {
        const MeshHandle mesh = loadAsset<MeshAsset>(name, desk.resources());
        REQUIRE(mesh);
        REQUIRE(awaitAsyncLoads(desk.resources()));
        return mesh;
    }

    float height(MeshHandle mesh) {
        float top = 0.0f;
        for (const Vertex& vertex : desk.resources().get(mesh).vertices) {
            top = std::max(top, vertex.position.y);
        }
        return top;
    }

    bool landedPast(MeshHandle mesh, uint64_t version) {
        loader.update(desk.ec.frame);
        return desk.resources().get(mesh).version() != version;
    }

    bool staysAt(MeshHandle mesh, uint64_t version) {
        for (int frame = 0; frame < 40; ++frame) {
            if (landedPast(mesh, version)) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return true;
    }
};

} // namespace

TEST("a look cooks a loaded model again once the buffer it names is back, and reads it again only where it changed") {
    Looks at;
    const AssetFolder& folder = AssetFolder::project();
    const std::string name = "assets/box.gltf:mesh0";
    const Gltf low  = boxes({1.0f});
    const Gltf high = boxes({3.0f, 2.0f});
    writeText(at.root / "assets/box.gltf", naming(low, "box.bin"));
    writeText(at.root / "assets/box.bin", low.bin);
    const MeshHandle mesh = at.mesh(name);
    const uint64_t   read = at.desk.resources().get(mesh).version();

    fs::remove(at.root / "assets/box.bin");
    at.look();
    CHECK(at.desk.said("1 asset(s) changed on disk do not cook"));
    CHECK(!folder.contains(name));
    // It would fail in the same way, so it is not read again until one of its files changes.
    CHECK(countInLog("Model load failed") == 1);
    at.look();
    CHECK(countInLog("Model load failed") == 1);

    writeText(at.root / "assets/box.bin", low.bin);
    at.look();
    CHECK(folder.contains(name));
    CHECK(at.staysAt(mesh, read));

    // As an exporter writes them, with a look between the two files.
    saveAgain(at.root / "assets/box.gltf", [&] {
        writeText(at.root / "assets/box.gltf", naming(high, "box.bin"));
    });
    at.look();
    CHECK(at.height(mesh) == 1.0f);
    writeText(at.root / "assets/box.bin", high.bin);
    at.look();
    WAIT_FOR(at.landedPast(mesh, read));
    CHECK(at.height(mesh) == 3.0f);
}

TEST("a look unwraps what the open world holds fixed beside the other cooks, and the next one reads it again with its charts, not as a file that changed") {
    Looks at;
    const AssetFolder& folder = AssetFolder::project();
    const std::string name    = "assets/box.gltf:mesh0";
    writeText(at.root / "assets/box.gltf", boxes({1.0f}).text());
    const MeshHandle box = at.mesh(name);
    Mesh draw;
    draw.mesh     = box;
    draw.material = at.desk.resources().add(MaterialAsset{}, "paint");
    Scene& scene = at.desk.scene();
    const EntityId stands = scene.createEntity();
    scene.add(stands, draw);
    at.look();
    at.look();
    CHECK(at.cook().unwrapsLeft() == 0u);
    CHECK(!folder.find(name, LIGHTMAP_USE));

    scene.get<Mesh>(stands).movable = false;
    const uint64_t read = at.desk.resources().get(box).version();
    at.look();
    WAIT_FOR(at.cook().unwrapsLeft() == 0u);
    CHECK(folder.find(name, LIGHTMAP_USE));
    const uint64_t rows = folder.revision();
    at.look();
    // Its charts are cooked, so the look that reads them unwraps nothing again.
    CHECK(at.cook().unwrapsLeft() == 0u);
    CHECK(folder.revision() == rows);
    WAIT_FOR(at.landedPast(box, read));
    const MeshAsset& charted = at.desk.resources().get(box);
    CHECK(charted.lightmapUVs.size() == charted.vertices.size());
    CHECK(!at.desk.said("changed on disk"));
    at.look();
    CHECK(at.cook().unwrapsLeft() == 0u);
}

TEST("an unwrap under way is left once nothing fixed draws its mesh") {
    Looks at;
    AssetFolder& folder    = AssetFolder::project();
    const std::string name = "assets/ground.obj:mesh0";
    // Enough triangles that the look after the next finds the unwrap still under way.
    writeText(at.root / "assets/ground.obj", hills(160));
    Mesh draw;
    draw.mesh     = at.mesh(name);
    draw.material = at.desk.resources().add(MaterialAsset{}, "paint");
    draw.movable  = false;
    Scene& scene = at.desk.scene();
    const EntityId stands = scene.createEntity();
    scene.add(stands, draw);
    at.look();
    WAIT_FOR(at.cook().unwrapsLeft() > 0u);

    scene.get<Mesh>(stands).movable = true;
    at.look();
    WAIT_FOR(at.cook().unwrapsLeft() == 0u);
    CHECK(!folder.find(name, LIGHTMAP_USE));
    CHECK(!folder.failsStill(name, LIGHTMAP_USE));
}

TEST("a look cooks a file of motion alone once its settings name a rig, and once that rig is there") {
    Looks at;
    const AssetFolder& folder = AssetFolder::project();
    const std::string  clip   = "assets/sway.gltf:clip0";
    writeText(at.root / "assets/sway.gltf", motionGltf());
    at.look();
    at.look();
    CHECK(!folder.contains(clip));
    CHECK(countInLog("the file has no rig of its own") == 1);

    writeText(
        at.root / "assets/sway.gltf.import",
        R"({"clips": {"clip0": {"rig": "assets/bot.gltf:skeleton"}}})"
    );
    at.look();
    CHECK(!folder.contains(clip));
    CHECK(countInLog("the file has no rig of its own") == 1);

    writeText(at.root / "assets/bot.gltf", riggedGltf());
    at.look();
    CHECK(folder.contains(clip));
}

TEST("a look reads a loaded part again though another part's load cooked their file first") {
    Looks at;
    const fs::path file = at.root / "assets/boxes.glb";
    writeText(file, boxes({1.0f, 1.0f}).binary());
    const MeshHandle first = at.mesh("assets/boxes.glb:mesh0");
    const uint64_t   read  = at.desk.resources().get(first).version();

    saveAgain(file, [&] { writeText(file, boxes({3.0f, 3.0f}).binary()); });
    CHECK(at.height(at.mesh("assets/boxes.glb:mesh1")) == 3.0f);
    at.look();
    WAIT_FOR(at.landedPast(first, read));
    CHECK(at.height(first) == 3.0f);

    // The asset now holds what its row names, so the next look reads nothing.
    const uint64_t again = at.desk.resources().get(first).version();
    at.look();
    CHECK(at.staysAt(first, again));
}

TEST("a look reads no material back that the editor saved, under an edit made since or an undo past the save") {
    Looks at;
    ResourceManager& resources = at.desk.resources();
    writeText(at.root / "assets/wall.material", R"({"roughness": 0.25})");
    const MaterialHandle wall = loadAsset<MaterialAsset>("assets/wall.material", resources);
    REQUIRE(wall);
    MaterialAsset asRead(resources.get(wall));
    const auto roughen = [&](float roughness) {
        resources.edit(wall).roughness = roughness;
        resources.commit(wall);
    };

    // The look is asked for before the save and made after it.
    std::atomic<bool> saved{false};
    at.cook().post("a test's hold", [&saved]() -> EditorCook::Completion {
        while (!saved) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return {};
    });
    roughen(0.5f);
    at.cook().look(at.desk.ec);
    const bool written = writeAssets(resources).materials;
    saved = true;
    REQUIRE(written);
    roughen(0.75f);
    at.desk.runCook();
    CHECK(resources.get(wall).roughness == 0.75f);
    at.look();
    CHECK(resources.get(wall).roughness == 0.75f);

    REQUIRE(resources.swapValue(wall, asRead));
    at.look();
    CHECK(resources.get(wall).roughness == 0.25f);
    CHECK(!at.desk.said("Reloaded"));

    // Changed by another program, it is read again.
    const fs::path file = at.root / "assets/wall.material";
    saveAgain(file, [&] { writeText(file, R"({"roughness": 0.125})"); });
    at.look();
    CHECK(resources.get(wall).roughness == 0.125f);
}

TEST("files changed outside are read again over unsaved edits as one step: a warning names them, Undo brings the edits back, and a save writes those") {
    Looks at;
    Desk& desk = at.desk;
    ResourceManager& resources = desk.resources();
    CommandStack& history = desk.state.document.commands;
    const std::string wallName = "assets/wall.material";
    const fs::path wallFile = at.root / wallName;
    writeText(wallFile, R"({"roughness": 0.25})");
    const MaterialHandle wall = loadAsset<MaterialAsset>(wallName, resources);
    REQUIRE(wall);
    const TerrainHandle ground = EditorActions::createNewTerrain(resources);
    const fs::path groundFile  = at.root / resources.get(ground).name();
    const auto raise = [&](float height) {
        const auto level = [&](TerrainAsset& terrain) { terrain.heights.assign(terrain.vertexCount(), height); };
        TerrainEditCommand::apply(resources, history, ground, level, "Edit Terrain");
        history.endGesture();
    };
    const auto stands = [&](float roughness, float height) {
        const std::vector<float>& heights = resources.get(ground).heights;
        const auto level = std::count(heights.begin(), heights.end(), height);
        return resources.get(wall).roughness == roughness && level == static_cast<int64_t>(heights.size());
    };
    raise(1.0f);
    REQUIRE(writeAssets(resources).missed().empty());
    const std::string theirGround = readText(groundFile);
    raise(2.0f);
    REQUIRE(writeAssets(resources).missed().empty());
    history.markSaved();

    raise(3.0f);
    const MaterialAsset before(resources.get(wall));
    resources.edit(wall).roughness = 0.5f;
    resources.commit(wall);
    history.push(std::make_unique<MaterialEditCommand>(resources, wall, before, "Edit Material"));
    history.endGesture();
    const size_t depth = history.undoDepth();
    saveAgain(wallFile, [&] { writeText(wallFile, R"({"roughness": 0.125})"); });
    saveAgain(groundFile, [&] { writeText(groundFile, theirGround); });
    at.look();
    CHECK(stands(0.125f, 1.0f));
    CHECK(history.undoDepth() == depth + 1);
    CHECK(desk.said(" and 1 other file(s) changed outside the editor: read again, and one Undo brings back what you had"));
    CHECK(countInLog(wallName + " changed outside the editor: read again") == 1);
    CHECK(!desk.said("Reloaded"));

    history.undo(desk.scene(), desk.state);
    at.look();
    at.look();
    CHECK(stands(0.5f, 3.0f));
    // The files are not as the last save left them, so nothing undone gives a saved scene.
    history.undo(desk.scene(), desk.state);
    history.undo(desk.scene(), desk.state);
    CHECK(stands(0.25f, 2.0f));
    CHECK(history.isDirty());

    history.redo(desk.scene(), desk.state);
    history.redo(desk.scene(), desk.state);
    REQUIRE(writeAssets(resources).missed().empty());
    CHECK(parseJson(readText(wallFile)).at("roughness") == 0.5);
    CHECK(!holds(groundFile, theirGround));
    history.redo(desk.scene(), desk.state);
    CHECK(stands(0.125f, 1.0f));
}

TEST("a file changed outside is read as a step where the history has one of its asset, saved or undone, so none puts old values into it, and a saved scene stays saved") {
    Looks at;
    Desk& desk = at.desk;
    ResourceManager& resources = desk.resources();
    CommandStack& history = desk.state.document.commands;
    const fs::path file = at.root / "assets/wall.material";
    writeText(file, R"({"roughness": 0.25, "metallic": 0.25})");
    const MaterialHandle wall = loadAsset<MaterialAsset>("assets/wall.material", resources);
    REQUIRE(wall);
    const auto roughen = [&](float roughness) {
        const MaterialAsset before(resources.get(wall));
        resources.edit(wall).roughness = roughness;
        resources.commit(wall);
        history.push(std::make_unique<MaterialEditCommand>(resources, wall, before, "Edit Material"));
        history.endGesture();
    };
    const auto stands = [&](float roughness, float metallic) {
        return resources.get(wall).roughness == roughness && resources.get(wall).metallic == metallic;
    };
    roughen(0.5f);
    REQUIRE(writeAssets(resources).missed().empty());
    history.markSaved();

    saveAgain(file, [&] { writeText(file, R"({"roughness": 0.5, "metallic": 0.75})"); });
    at.look();
    CHECK(stands(0.5f, 0.75f));
    CHECK(!history.isDirty());
    CHECK(desk.said("wall.material changed outside the editor: read again"));
    history.undo(desk.scene(), desk.state);
    CHECK(stands(0.5f, 0.25f));
    CHECK(history.isDirty());
    history.undo(desk.scene(), desk.state);
    CHECK(stands(0.25f, 0.25f));
    history.redo(desk.scene(), desk.state);
    history.redo(desk.scene(), desk.state);
    CHECK(stands(0.5f, 0.75f));
    CHECK(!history.isDirty());

    roughen(0.875f);
    history.undo(desk.scene(), desk.state);
    REQUIRE(history.canRedo());
    saveAgain(file, [&] { writeText(file, R"({"roughness": 0.125, "metallic": 0.5})"); });
    at.look();
    CHECK(stands(0.125f, 0.5f));
    CHECK(!history.canRedo());
    CHECK(!history.isDirty());
}

TEST("a brush stroke that was saved is undone on the ground it left, not in a file that changed outside since") {
    Looks at;
    Desk& desk = at.desk;
    ResourceManager& resources = desk.resources();
    CommandStack& history = desk.state.document.commands;
    const TerrainHandle ground = EditorActions::createNewTerrain(resources);
    const fs::path file = at.root / resources.get(ground).name();
    const auto level = [&](const GridRegion& region, float height) {
        TerrainAsset& terrain = resources.edit(ground);
        for (int j = region.j0; j <= region.j1; ++j) {
            for (int i = region.i0; i <= region.i1; ++i) terrain.heights[j * terrain.resolution + i] = height;
        }
        resources.commit(ground);
    };
    const auto standing = [&](float height) {
        const std::vector<float>& heights = resources.get(ground).heights;
        return static_cast<int>(std::count(heights.begin(), heights.end(), height));
    };
    const int side = static_cast<int>(resources.get(ground).resolution);
    level({0, 0, side - 1, side - 1}, 5.0f);
    REQUIRE(writeAssets(resources).missed().empty());
    const std::string theirs = readText(file);

    level({0, 0, side - 1, side - 1}, 1.0f);
    const GridRegion touched{4, 4, 7, 7};
    std::vector<TerrainStrokeCommand::Stroke> strokes(1);
    strokes[0].region = touched;
    strokes[0].before = TerrainStrokeCommand::Patch::cut(resources.get(ground), touched);
    level(touched, 2.0f);
    strokes[0].after = TerrainStrokeCommand::Patch::cut(resources.get(ground), touched);
    history.push(std::make_unique<TerrainStrokeCommand>(resources, ground, std::move(strokes), "Raise"));
    REQUIRE(writeAssets(resources).missed().empty());
    history.markSaved();

    saveAgain(file, [&] { writeText(file, theirs); });
    at.look();
    REQUIRE(standing(5.0f) == side * side);
    history.undo(desk.scene(), desk.state);
    CHECK(standing(2.0f) == 16);
    CHECK(standing(1.0f) == side * side - 16);
    history.undo(desk.scene(), desk.state);
    CHECK(standing(1.0f) == side * side);
    history.redo(desk.scene(), desk.state);
    history.redo(desk.scene(), desk.state);
    CHECK(standing(5.0f) == side * side);
}

TEST("a file changed outside is read again without a step where the history has none of its asset, and only once a gesture is over") {
    Looks at;
    Desk& desk = at.desk;
    ResourceManager& resources = desk.resources();
    CommandStack& history = desk.state.document.commands;
    const fs::path file = at.root / "assets/wall.material";
    writeText(file, R"({"roughness": 0.25})");
    const MaterialHandle wall  = loadAsset<MaterialAsset>("assets/wall.material", resources);
    const MaterialHandle other = resources.add(MaterialAsset{}, "assets/other.material");
    REQUIRE(wall);
    history.push(std::make_unique<MaterialEditCommand>(resources, other, MaterialAsset{}, "Edit Material"));

    history.beginGesture();
    saveAgain(file, [&] { writeText(file, R"({"roughness": 0.125})"); });
    at.look();
    CHECK(resources.get(wall).roughness == 0.25f);
    history.endGesture();
    desk.runCook();
    CHECK(resources.get(wall).roughness == 0.125f);
    CHECK(desk.said("Reloaded 1 asset(s) changed on disk"));
    CHECK(history.undoDepth() == 1);
}

TEST("a material that only the game changed is unedited after Stop, so a file changed outside takes nothing of the person's") {
    Looks at;
    Desk& desk = at.desk;
    ResourceManager& resources = desk.resources();
    const fs::path file = at.root / "assets/wall.material";
    writeText(file, R"({"roughness": 0.25})");
    const MaterialHandle wall = loadAsset<MaterialAsset>("assets/wall.material", resources);
    REQUIRE(wall);
    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Empty);
    desk.startPlay();
    resources.edit(wall).roughness = 0.5f;
    resources.commit(wall);
    desk.stop();
    REQUIRE(resources.get(wall).roughness == 0.25f);
    CHECK(resources.get(wall).isAsRead());

    saveAgain(file, [&] { writeText(file, R"({"roughness": 0.125})"); });
    at.look();
    CHECK(resources.get(wall).roughness == 0.125f);
    CHECK(desk.said("Reloaded 1 asset(s) changed on disk"));
    CHECK(desk.state.document.commands.undoDepth() == 1);
}

TEST("a material another program changed while a game ran, and a world it loaded read, is read again after Stop, and no save writes over it") {
    Looks at;
    ResourceManager& resources = at.desk.resources();
    const std::string name = "assets/wall.material";
    const fs::path file = at.root / name;
    writeText(file, R"({"roughness": 0.25})");
    const MaterialHandle wall = loadAsset<MaterialAsset>(name, resources);
    REQUIRE(wall);
    // It differs from what was read, so a world that loads reads it again.
    resources.edit(wall).roughness = 0.5f;
    resources.commit(wall);
    REQUIRE(writeAssets(resources).materials);

    at.desk.startPlay();
    const std::string theirs = R"({"roughness": 0.75})";
    saveAgain(file, [&] { writeText(file, theirs); });
    REQUIRE(reloadAsset(AssetType::Material, name, {}, resources));
    REQUIRE(resources.get(wall).roughness == 0.75f);
    at.desk.stop();
    REQUIRE(resources.get(wall).roughness == 0.5f);

    writeAssets(resources);
    CHECK(holds(file, theirs));
    at.look();
    CHECK(resources.get(wall).roughness == 0.75f);
}

TEST("a save at the prompt in play writes over no material or terrain changed outside: it names them, the quit is dropped, and the next look reads them") {
    Looks at;
    Desk& desk = at.desk;
    ResourceManager& resources = desk.resources();
    const fs::path wallFile  = at.root / "assets/wall.material";
    const fs::path floorFile = at.root / "assets/floor.material";
    for (const fs::path& file : {wallFile, floorFile}) writeText(file, R"({"roughness": 0.25})");
    const MaterialHandle wall = loadAsset<MaterialAsset>("assets/wall.material", resources);
    REQUIRE(wall);
    REQUIRE(loadAsset<MaterialAsset>("assets/floor.material", resources));
    const TerrainHandle ground   = EditorActions::createNewTerrain(resources);
    const std::string groundName = resources.get(ground).name();
    const fs::path groundFile    = at.root / groundName;
    const auto raise = [&](float height) {
        resources.edit(ground).heights[0] = height;
        resources.commit(ground);
    };
    raise(1.0f);
    REQUIRE(writeAssets(resources).missed().empty());
    const std::string theirGround = readText(groundFile);
    raise(2.0f);
    REQUIRE(writeAssets(resources).missed().empty());

    // Only the floor has no unsaved change.
    raise(3.0f);
    resources.edit(wall).roughness = 0.5f;
    resources.commit(wall);
    desk.state.document.path = (at.root / Roots::Folder::scenes / "level.json").string();
    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube);
    desk.startPlay();
    const std::string theirs = R"({"roughness": 0.125})";
    for (const fs::path& file : {wallFile, floorFile}) saveAgain(file, [&] { writeText(file, theirs); });
    saveAgain(groundFile, [&] { writeText(groundFile, theirGround); });

    ScriptModule module;
    WorldChanges& changes = desk.state.shell.changes;
    const auto quitSaving = [&] {
        changes.request(WorldChange::Quit);
        REQUIRE(changes.waitsOnPrompt(desk.state, desk.ec.frame.project));
        changes.save();
        changes.resolve(desk.ec, module);
    };
    quitSaving();
    CHECK(desk.said(groundName + " and 1 other file(s) changed outside the editor"));
    CHECK(!desk.ec.frame.ending);
    CHECK(desk.state.document.commands.isDirty());
    CHECK(holds(wallFile, theirs));
    CHECK(holds(floorFile, theirs));
    CHECK(holds(groundFile, theirGround));

    at.look();
    CHECK(resources.get(wall).roughness == 0.125f);
    CHECK(resources.get(ground).heights[0] == 1.0f);
    quitSaving();
    CHECK(desk.ec.frame.ending);
    CHECK(holds(wallFile, theirs));
    CHECK(holds(groundFile, theirGround));
}

TEST("a material saved while its cook fails is saved again once there is room, and no other program is blamed") {
    Looks at;
    ResourceManager& resources = at.desk.resources();
    AssetFolder& folder = AssetFolder::project();
    const std::string name = "assets/wall.material";
    const fs::path file = at.root / name;
    writeText(file, R"({"roughness": 0.25})");
    const MaterialHandle wall = loadAsset<MaterialAsset>(name, resources);
    REQUIRE(wall);
    const auto roughen = [&](float roughness) {
        resources.edit(wall).roughness = roughness;
        resources.commit(wall);
    };

    // A file stands where the folder of the cooked files was, so no cook can write.
    const fs::path cooked = folder.cookedDir();
    const fs::path aside  = at.root / "aside";
    fs::rename(cooked, aside);
    writeText(cooked, "in the way");
    roughen(0.5f);
    CHECK(writeAssets(resources).missed().empty());
    fs::remove(cooked);
    fs::rename(aside, cooked);
    REQUIRE(parseJson(readText(file)).at("roughness") == 0.5);
    REQUIRE(!folder.contains(name));

    at.look();
    CHECK(resources.get(wall).roughness == 0.5f);
    roughen(0.75f);
    CHECK(writeAssets(resources).missed().empty());
    CHECK(parseJson(readText(file)).at("roughness") == 0.75);
    CHECK(folder.contains(name));
}

TEST("a file another program left that does not read is written over by no save, which says to mend or delete it, and deleted it is written") {
    Looks at;
    ResourceManager& resources = at.desk.resources();
    const std::string wallName = "assets/wall.material";
    writeText(at.root / wallName, R"({"roughness": 0.25})");
    const MaterialHandle wall = loadAsset<MaterialAsset>(wallName, resources);
    REQUIRE(wall);
    const TerrainHandle ground   = EditorActions::createNewTerrain(resources);
    const std::string groundName = resources.get(ground).name();
    REQUIRE(writeAssets(resources).missed().empty());
    const std::string whole = readText(at.root / groundName);

    const auto left = [&](const std::string& name, const std::string& torn) {
        const fs::path file = at.root / name;
        saveAgain(file, [&] { writeText(file, torn); });
        const std::string said = name
            + " was changed outside the editor and does not read: mend or delete it";
        CHECK(writeAssets(resources).missed() == said);
        at.look();
        CHECK(writeAssets(resources).missed() == said);
        CHECK(holds(file, torn));
        fs::remove(file);
        CHECK(writeAssets(resources).missed().empty());
        CHECK(fs::exists(file));
    };
    resources.edit(wall).roughness = 0.5f;
    resources.commit(wall);
    left(wallName, "<<<<<<< ours\n{\"roughness\": 0.75}\n");
    CHECK(parseJson(readText(at.root / wallName)).at("roughness") == 0.5);
    resources.edit(ground).heights[0] = 2.0f;
    resources.commit(ground);
    left(groundName, whole.substr(0, whole.size() - 8));
    CHECK(resources.get(ground).heights[0] == 2.0f);
}

TEST("a look saves the stamp of a file whose time alone moved, so the next session does not read it") {
    Looks at;
    const fs::path file = at.root / "assets/wall.material";
    writeText(file, R"({"roughness": 0.25})");
    REQUIRE(loadAsset<MaterialAsset>("assets/wall.material", at.desk.resources()));
    const fs::file_time_type moved = fs::last_write_time(file) + std::chrono::seconds(2);
    fs::last_write_time(file, moved);
    at.look();
    const json stamps = parseJson(readText(AssetFolder::project().tableFile())).at("stamps");
    CHECK(stamps.at("assets/wall.material")[1].get<int64_t>() == moved.time_since_epoch().count());
}

// A file name on Windows is UTF-16, so only a system whose names are bytes can have this one.
#if !defined(_WIN32)

TEST("a look leaves out a file whose name is not UTF-8, said once, and the looks and the cooks after it go on") {
    Looks at;
    const std::string material = R"({"roughness": 0.25})";
    writeText(at.root / "assets/caf\xe9.material", material);
    writeText(at.root / "assets/wall.material", material);
    at.look();
    CHECK(at.cook().files() == std::vector<std::string>{"assets/wall.material"});
    writeText(at.root / "assets/floor.material", material);
    at.look();
    CHECK(AssetFolder::project().contains("assets/floor.material"));
    CHECK(countInLog("its name is not UTF-8") == 1);
    CHECK(countInLog("ended in an exception") == 0);
}

#endif

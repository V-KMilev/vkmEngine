// The editor and a project's files: renamed, moved, deleted, changed on disk and imported.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "actions/asset_actions.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "cook/cook.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/settings/environment.h"
#include "editor_core_context.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/terrain_file.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "session/asset/asset_files.h"
#include "session/asset/editor_cook.h"
#include "session/asset/file_import.h"
#include "system/async_loader/async_loader_system.h"
#include "undo/command_stack.h"

#include "editor/desk.h"
#include "harness/art.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

namespace fs = std::filesystem;

std::string png(uint8_t shade) { return pngBytes(4, 4, 3, std::vector<uint8_t>(4 * 4 * 3, shade)); }

void saveAgain(const fs::path& path, const std::string& bytes) {
    const auto before = fs::last_write_time(path);
    writeText(path, bytes);
    fs::last_write_time(path, before + std::chrono::seconds(2));
}

TextureHandle loaded(Desk& desk, const std::string& name) {
    const TextureHandle texture = loadTexture(name, {}, desk.resources());
    awaitAsyncLoads(desk.resources());
    return texture;
}

// An asset read again is not marked as loading, so only the frame's own loader takes what lands for it.
bool landedPast(Desk& desk, AsyncLoaderSystem& loader, TextureHandle texture, uint64_t version) {
    loader.update(desk.ec.frame);
    return desk.resources().get(texture).version() != version;
}

bool staysAt(Desk& desk, AsyncLoaderSystem& loader, TextureHandle texture, uint64_t version) {
    for (int frame = 0; frame < 40; ++frame) {
        if (landedPast(desk, loader, texture, version)) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

struct Yard {
    std::string brick = "assets/textures/brick.png";
    std::string wall  = "assets/materials/wall.material";
    std::string scene = "scenes/yard.json";
};

Yard writeYard() {
    Yard yard;
    const fs::path root = Roots::projectRoot();
    writeText(root / yard.brick, png(60));
    writeText(root / yard.wall, "{\n  \"textures\": {\n    \"albedo\": \"" + yard.brick + "\"\n  }\n}\n");
    writeText(root / yard.scene, "{\"assets\": {\"materials\": [\"" + yard.wall + "\"]}, \"entities\": []}\n");
    return yard;
}

} // namespace

TEST("a file renamed is named so by every file of the project, its asset keeps its handle, and undo moves it back") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const Yard yard = writeYard();
    const TextureHandle brick = loaded(desk, yard.brick);
    REQUIRE(brick);

    CHECK(EditorActions::renameAsset(desk.ec, AssetType::Texture, brick.key, "stone"));
    const std::string stone = "assets/textures/stone.png";
    CHECK(!fs::exists(root / yard.brick));
    CHECK(holds(root / stone, png(60)));
    CHECK(readText(root / yard.wall).find("\"" + stone + "\"") != std::string::npos);
    CHECK(readText(root / yard.wall).find(yard.brick) == std::string::npos);
    CHECK(desk.resources().get(brick).name() == stone);
    CHECK(desk.resources().findByName<TextureAsset>(stone) == brick);
    AssetFolder::project().open();
    CHECK(AssetFolder::project().find(stone, "Color").has_value());
    CHECK(!AssetFolder::project().find(yard.brick, "Color").has_value());
    const MaterialHandle wall = loadAsset<MaterialAsset>(yard.wall, desk.resources());
    REQUIRE(wall);
    CHECK(desk.resources().get(wall).albedoTexture == brick);

    EditorActions::undo(desk.ec);
    CHECK(holds(root / yard.brick, png(60)));
    CHECK(!fs::exists(root / stone));
    CHECK(readText(root / yard.wall).find("\"" + yard.brick + "\"") != std::string::npos);
    CHECK(desk.resources().get(brick).name() == yard.brick);
}

TEST("a rename that writes the open scene's file is the editor's own change: Save then writes, after an undo too, and a change from outside is still caught") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const Yard yard = writeYard();
    const fs::path scene = root / yard.scene;
    World author;
    Mesh drawn;
    drawn.material = loadAsset<MaterialAsset>(yard.wall, author.resources);
    author.scene.add(author.scene.createEntity(), drawn);
    REQUIRE(SceneSerializer::save(author.scene, author.resources, scene.string()));
    desk.open(scene.string());
    REQUIRE(desk.state.document.path == scene.string());
    const MaterialHandle wall = desk.resources().findByName<MaterialAsset>(yard.wall);
    REQUIRE(wall);
    const std::string stone   = "assets/materials/stone.material";
    const std::string outside = "changed outside the editor";

    REQUIRE(EditorActions::renameAsset(desk.ec, AssetType::Material, wall.key, "stone"));
    REQUIRE(readText(scene).find("\"" + stone + "\"") != std::string::npos);
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!desk.said(outside));
    CHECK(!desk.state.document.commands.isDirty());

    EditorActions::undo(desk.ec);
    REQUIRE(readText(scene).find("\"" + yard.wall + "\"") != std::string::npos);
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!desk.said(outside));
    CHECK(!desk.state.document.commands.isDirty());

    saveAgain(scene, readText(scene) + "\n");
    EditorActions::redo(desk.ec);
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(desk.said(outside));
}

TEST("a rename reaches the files that the open scene names as text, its sky's image and a text's font, and undo takes it back") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    Scene& scene = desk.scene();
    const std::string noon = "assets/skies/noon.hdr";
    const std::string sign = "assets/fonts/sign.ttf";
    writeText(root / noon, "a sky");
    writeText(root / sign, "a font");
    const EntityId shop = scene.createEntity();
    scene.add(shop, UIText{}).font = sign;
    scene.environment().sky.hdrPath = noon;

    REQUIRE(EditorActions::moveFile(desk.ec, noon, "assets/skies/dusk.hdr"));
    REQUIRE(EditorActions::moveFile(desk.ec, sign, "assets/fonts/poster.ttf"));
    CHECK(scene.environment().sky.hdrPath == "assets/skies/dusk.hdr");
    CHECK(scene.get<UIText>(shop).font == "assets/fonts/poster.ttf");
    for (int back = 0; back < 2; ++back) EditorActions::undo(desk.ec);
    CHECK(scene.environment().sky.hdrPath == noon);
    CHECK(scene.get<UIText>(shop).font == sign);
}

TEST("a rename whose undo is refused leaves the history, which goes on with the step before it") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const Yard yard = writeYard();
    const TextureHandle brick = loaded(desk, yard.brick);
    REQUIRE(brick);
    const EntityId crate = EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Empty);
    desk.state.document.commands.endGesture();
    REQUIRE(EditorActions::renameAsset(desk.ec, AssetType::Texture, brick.key, "stone"));
    const CommandStack& history = desk.state.document.commands;
    REQUIRE(history.undoDepth() == 2u);

    writeText(root / yard.brick, png(90));
    EditorActions::undo(desk.ec);
    CHECK(desk.said("is taken"));
    CHECK(holds(root / "assets/textures/stone.png", png(60)));
    CHECK(history.undoDepth() == 1u);
    CHECK(history.redoDepth() == 0u);
    EditorActions::undo(desk.ec);
    CHECK(!desk.scene().isAlive(crate));
}

TEST("a rename to a taken name, another extension or a name that Windows refuses is refused, and moves nothing") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const Yard yard = writeYard();
    writeText(root / "assets/textures/taken.png", png(90));
    const TextureHandle brick = loaded(desk, yard.brick);
    REQUIRE(brick);

    CHECK(!EditorActions::renameAsset(desk.ec, AssetType::Texture, brick.key, "taken"));
    CHECK(desk.said("is taken"));
    CHECK(!EditorActions::renameAsset(desk.ec, AssetType::Texture, brick.key, "brick.jpg"));
    CHECK(desk.said("keeps its extension"));
    CHECK(!EditorActions::renameAsset(desk.ec, AssetType::Texture, brick.key, "wall: north"));
    CHECK(desk.said("takes assets/textures/wall north.png"));
    CHECK(!EditorActions::renameAsset(desk.ec, AssetType::Texture, brick.key, "walls: north/brick"));
    CHECK(desk.said("takes walls north/brick.png"));
    CHECK(holds(root / yard.brick, png(60)));
    CHECK(desk.resources().get(brick).name() == yard.brick);
    CHECK(desk.state.document.commands.undoDepth() == 0u);
}

TEST("a file moved to another folder keeps its settings beside it") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const Yard yard = writeYard();
    writeText(root / (yard.brick + ".import"), "{\"wrap\": \"clamp\"}\n");
    const TextureHandle brick = loaded(desk, yard.brick);
    REQUIRE(brick);

    const std::string moved = "assets/walls/brick.png";
    CHECK(EditorActions::renameAsset(desk.ec, AssetType::Texture, brick.key, moved));
    CHECK(fs::exists(root / moved));
    CHECK(holds(root / (moved + ".import"), "{\"wrap\": \"clamp\"}\n"));
    CHECK(!fs::exists(root / (yard.brick + ".import")));
    CHECK(desk.resources().get(brick).name() == moved);
}

TEST("a file deleted is gone from disk and from the table, and is refused while a scene not open names it") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const Yard yard = writeYard();
    const TextureHandle brick = loaded(desk, yard.brick);
    REQUIRE(brick);

    CHECK(!EditorActions::deleteAsset(desk.ec, AssetType::Texture, brick.key));
    CHECK(desk.said(yard.wall));
    CHECK(fs::exists(root / yard.brick));
    CHECK(desk.resources().isAlive(brick));

    fs::remove(root / yard.wall);
    CHECK(EditorActions::deleteAsset(desk.ec, AssetType::Texture, brick.key));
    CHECK(!fs::exists(root / yard.brick));
    CHECK(!desk.resources().isAlive(brick));
    AssetFolder::project().open();
    CHECK(!AssetFolder::project().contains(yard.brick));
}

TEST("a file that the project's settings name is neither renamed nor deleted, though they are not saved yet") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const std::string logo = "assets/textures/logo.png";
    writeText(root / logo, png(60));
    const TextureHandle picture = loaded(desk, logo);
    REQUIRE(picture);

    Project& project = desk.ec.frame.project;
    project.icon = logo;
    CHECK(!EditorActions::renameAsset(desk.ec, AssetType::Texture, picture.key, "mark"));
    CHECK(!EditorActions::deleteAsset(desk.ec, AssetType::Texture, picture.key));
    CHECK(desk.said("project.json names " + logo));
    CHECK(fs::exists(root / logo));

    project.icon.clear();
    CHECK(EditorActions::renameAsset(desk.ec, AssetType::Texture, picture.key, "mark"));
}

TEST("a file that does not read may name any other: it refuses a delete, and a rename says that it may have the old path still") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const std::string brick  = "assets/textures/brick.png";
    const std::string ground = "assets/terrain/hill.terrain";
    writeText(root / brick, png(60));
    writeText(root / ground, "of another engine");
    writeText(root / "assets/materials/bare.material", "");
    const TextureHandle picture = loaded(desk, brick);
    REQUIRE(picture);

    CHECK(!EditorActions::deleteAsset(desk.ec, AssetType::Texture, picture.key));
    CHECK(desk.said(ground + " does not read, so it may name " + brick + ": not deleted"));
    CHECK(fs::exists(root / brick));
    CHECK(desk.resources().isAlive(picture));
    CHECK(EditorActions::renameAsset(desk.ec, AssetType::Texture, picture.key, "stone"));
    CHECK(desk.said("; 1 file(s) may still name the old path"));

    // The empty material reads, and names nothing.
    fs::remove(root / ground);
    CHECK(EditorActions::deleteAsset(desk.ec, AssetType::Texture, picture.key));
    CHECK(!fs::exists(root / "assets/textures/stone.png"));
}

TEST("a picture that a model names is neither renamed nor deleted, and the model does not leave its folder without it") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const std::string crate = "assets/models/kit/crate.fbx";
    const std::string paint = "assets/models/kit/maps/paint.png";
    writeText(root / crate, fbxText(boxFaces({0, 0, 0}, {1, 1, 1}), 0, "maps/paint.png"));
    writeText(root / paint, png(60));
    REQUIRE(Cook::cookFile(AssetFolder::project(), crate));
    const TextureHandle picture = loaded(desk, paint);
    REQUIRE(picture);

    // Nothing in the open world uses either.
    CHECK(!EditorActions::renameAsset(desk.ec, AssetType::Texture, picture.key, "wood"));
    CHECK(desk.said(crate + " names " + paint + " in its own file"));
    CHECK(!EditorActions::deleteAsset(desk.ec, AssetType::Texture, picture.key));
    CHECK(desk.said(crate + " names " + paint + ": not deleted"));
    CHECK(!EditorActions::moveFile(desk.ec, crate, "assets/props/crate.fbx"));
    CHECK(desk.said(crate + " reads 1 file(s) beside it, which would stay behind"));
    CHECK(holds(root / paint, png(60)));
    CHECK(desk.resources().get(picture).name() == paint);
    CHECK(fs::exists(root / crate));

    CHECK(EditorActions::moveFile(desk.ec, crate, "assets/models/kit/box.fbx"));
    desk.runCook();
    fs::remove(root / paint);
    CHECK(EditorActions::moveFile(desk.ec, "assets/models/kit/box.fbx", "assets/props/box.fbx"));
    CHECK(fs::exists(root / "assets/props/box.fbx"));
}

TEST("a picture saved again outside the editor is read again in place by a look, its handle kept") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const Yard yard = writeYard();
    const TextureHandle brick = loaded(desk, yard.brick);
    REQUIRE(brick);
    const std::vector<uint8_t> before = desk.resources().get(brick).pixelData;
    const uint64_t version = desk.resources().get(brick).version();

    saveAgain(root / yard.brick, png(200));
    EditorCook& cook = *desk.state.project.cook;
    cook.look(desk.ec);
    desk.runCook();
    AsyncLoaderSystem loader;
    WAIT_FOR(landedPast(desk, loader, brick, version));
    CHECK(desk.resources().isAlive(brick));
    CHECK(desk.resources().findByName<TextureAsset>(yard.brick) == brick);
    CHECK(desk.resources().get(brick).pixelData != before);
    CHECK(desk.said("Reloaded 1 asset(s) changed on disk"));

    const uint64_t landed = desk.resources().get(brick).version();
    cook.look(desk.ec);
    desk.runCook();
    CHECK(staysAt(desk, loader, brick, landed));
}

TEST("a look lists the files under assets, cooks a model no row serves, and lets go of a row whose file is gone") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const Yard yard = writeYard();
    writeText(root / "assets/models/tile.obj", objText(boxFaces({0, 0, 0}, {1, 1, 1})));
    EditorCook& cook = *desk.state.project.cook;
    cook.look(desk.ec);
    desk.runCook();
    CHECK(cook.filesRevision() > 0);
    const std::vector<std::string>& files = cook.files();
    CHECK(std::find(files.begin(), files.end(), yard.brick) != files.end());
    CHECK(std::find(files.begin(), files.end(), "assets/models/tile.obj") != files.end());
    CHECK(AssetFolder::project().find("assets/models/tile.obj:mesh0", "").has_value());

    fs::remove(root / "assets/models/tile.obj");
    cook.look(desk.ec);
    desk.runCook();
    CHECK(!AssetFolder::project().contains("assets/models/tile.obj:mesh0"));
}

TEST("no look reads a file a rename wrote back over an edit not saved yet, and one changed on disk before it is read") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const Yard yard = writeYard();
    ResourceManager& resources = desk.resources();
    EditorCook& cook = *desk.state.project.cook;
    const std::string land = "assets/land.terrain";
    const std::string door = "assets/materials/door.material";
    fs::copy_file(root / yard.wall, root / door);
    ResourceManager authored;
    TerrainAsset    ground;
    ground.resolution = TerrainAsset::MIN_RESOLUTION;
    ground.size       = 20.0f;
    ground.heights.assign(ground.resolution * ground.resolution, 0.0f);
    ground.weights.assign(ground.heights.size() * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    ground.layers[0] = authored.add(MaterialAsset{}, yard.wall);
    REQUIRE(TerrainFile::write(root / land, ground, authored));
    const TerrainHandle  soil   = loadAsset<TerrainAsset>(land, resources);
    const MaterialHandle wall   = loadAsset<MaterialAsset>(yard.wall, resources);
    const MaterialHandle behind = loadAsset<MaterialAsset>(door, resources);
    REQUIRE(soil);
    REQUIRE(wall);
    REQUIRE(behind);
    REQUIRE(awaitAsyncLoads(resources));

    resources.edit(wall).roughness = 0.125f;
    resources.commit(wall);
    resources.edit(soil).heights[0] = 3.0f;
    resources.commit(soil);
    saveAgain(root / door, "{\"roughness\": 0.75, \"textures\": {\"albedo\": \"" + yard.brick + "\"}}");
    const std::string bricks = "assets/textures/bricks.png";
    const std::string paint  = "assets/materials/paint.material";
    const Project& project   = desk.ec.frame.project;
    REQUIRE(AssetFiles::move(yard.brick, bricks, project, resources, cook).refused.empty());
    REQUIRE(AssetFiles::move(yard.wall, paint, project, resources, cook).refused.empty());
    for (int look = 0; look < 2; ++look) {
        cook.look(desk.ec);
        desk.runCook();
    }
    CHECK(resources.get(wall).roughness == 0.125f);
    CHECK(resources.get(soil).heights[0] == 3.0f);
    CHECK(resources.get(behind).roughness == 0.75f);
    CHECK(desk.said("Reloaded 1 asset(s)"));

    // Only the new name was written into each file.
    CHECK(readText(root / paint).find(bricks) != std::string::npos);
    CHECK(readText(root / paint).find("0.125") == std::string::npos);
    const TerrainFile::Body body = TerrainFile::readBody(root / land);
    const TerrainFile::Decoded written = TerrainFile::decode(body.bytes.data(), body.bytes.size());
    CHECK(written.names.layers[0] == paint);
    CHECK(written.terrain.heights[0] == 0.0f);
}

TEST("a dropped model comes in without a picture that is missing and one outside its folder, and the log names both") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    const fs::path away  = scratch() / "downloads/crate";
    nlohmann::json crate = parseJson(riggedGltf());
    crate["images"].push_back({{"uri", "gone.png"}});
    crate["images"].push_back({{"uri", "../shared.png"}});
    writeText(away / "crate.gltf", crate.dump());
    writeText(away.parent_path() / "shared.png", png(60));

    FileImport::importFiles({(away / "crate.gltf").string()}, desk.state);
    desk.runCook();
    CHECK(desk.said("2 file(s) that crate.gltf names were not copied: the Console says why"));
    CHECK(countInLog("gone.png', which was not copied into the project: it is not there") == 1);
    CHECK(countInLog("shared.png', which was not copied into the project: it lies outside the model's folder") == 1);
    CHECK(AssetFolder::project().contains("assets/models/crate/crate.gltf:mesh0"));
}

// A file name on Windows is UTF-16, so only a system whose names are bytes can have this one.
#if !defined(_WIN32)

TEST("an import refuses a file whose name is not UTF-8, and brings a model in without the image named so") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    const fs::path away = scratch() / "downloads";
    nlohmann::json crate = parseJson(riggedGltf());
    crate["images"].push_back({{"uri", "caf%E9.png"}});
    writeText(away / "crate.gltf", crate.dump());
    writeText(away / "caf\xe9.png", png(60));

    FileImport::importFiles({(away / "caf\xe9.png").string()}, desk.state);
    desk.runCook();
    CHECK(desk.said("is not named in UTF-8"));
    CHECK(!fs::exists(root / "assets/textures"));
    FileImport::importFiles({(away / "crate.gltf").string()}, desk.state);
    desk.runCook();
    CHECK(desk.said("1 file(s) that crate.gltf names were not copied"));
    CHECK(AssetFolder::project().contains("assets/models/crate/crate.gltf:mesh0"));
    CHECK(!fs::exists(root / "assets/models/crate/caf\xe9.png"));
}

#endif

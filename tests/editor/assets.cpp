// How the asset browser lists assets and handles files dropped on the editor, and assets given to entities.

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "vkm_log/assert.h"

#include "actions/asset_actions.h"
#include "actions/asset_use.h"
#include "actions/asset_users.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/prefab_actions.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/settings/environment.h"
#include "io/asset/asset_folder.h"
#include "io/asset/texture_uses.h"
#include "engine_defaults.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "panels/asset_browser/asset_browser_panel.h"
#include "panels/asset_browser/asset_grid.h"
#include "panels/asset_browser/asset_kinds.h"
#include "panels/inspector/inspector_panel.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset/texture_params.h"
#include "session/asset/file_import.h"
#include "session/project/project_controller.h"
#include "system/async_loader/async_loader_system.h"
#include "system/audio/audio_system.h"
#include "system/script/module/script_module.h"
#include "system/ui/ui_fonts.h"
#include "view/view_placement.h"

#include "editor/desk.h"
#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/gltf.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;

namespace {

namespace fs = std::filesystem;

std::string png(uint8_t shade) { return pngBytes(4, 4, 3, std::vector<uint8_t>(4 * 4 * 3, shade)); }

void writeSound(const fs::path& path) { writeWav(path, 48000, 1, std::vector<int16_t>(48000, 1000)); }

int countUnder(const fs::path& dir) {
    int files = 0;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) files += entry.is_regular_file();
    return files;
}

bool lists(const std::vector<std::string>& names, const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

TextureAsset texel(TextureUsage usage, uint8_t shade) {
    TextureAsset texture;
    texture.params.width          = texture.params.height = 1;
    texture.params.internalFormat = inferInternalFormat(4, usage);
    texture.pixelData.assign(texelBytes(texture.params.internalFormat), shade);
    return texture;
}

void bringIn(Desk& desk, const fs::path& file) {
    FileImport::importFiles({file.string()}, desk.state);
    desk.runCook();
}

void dropModel(Desk& desk, const std::string& name) {
    const fs::path file = scratch() / "downloads" / (name + ".obj");
    writeText(file, objText(boxFaces({0, 0, 0}, {1, 1, 1})));
    FileImport::importFiles({file.string()}, desk.state);
}

bool cookedModel(const std::string& name) {
    return AssetFolder::project().contains("assets/models/" + name + "/" + name + ".obj:mesh0");
}

std::string sceneOfOne(const fs::path& root) {
    const std::string path = (root / Roots::Folder::scenes / "other.json").string();
    World author;
    author.scene.add(author.scene.createEntity(), makeName("Alone"));
    REQUIRE(SceneSerializer::save(author.scene, author.resources, path));
    return path;
}

} // namespace

TEST("a dropped file is copied into the project once, cooked and loaded, and one of the project's own is not copied") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    AssetFolder& table = AssetFolder::project();
    table.open();
    const fs::path textures = root / Roots::Folder::assets / "textures";
    const fs::path away     = scratch() / "downloads";
    writeText(away / "smoke.png", png(60));
    writeSound(away / "fire.wav");

    FileImport::importFiles({(away / "smoke.png").string(), (away / "fire.wav").string()}, desk.state);
    // Nothing of the import lands until the frame takes it.
    CHECK(!desk.resources().findByName<TextureAsset>("assets/textures/smoke.png"));
    desk.runCook();
    CHECK(holds(textures / "smoke.png", png(60)));
    CHECK(holds(root / Roots::Folder::assets / "audio" / "fire.wav", readText(away / "fire.wav")));
    const TextureHandle smoke = desk.resources().findByName<TextureAsset>("assets/textures/smoke.png");
    REQUIRE(smoke);
    awaitAsyncLoads(desk.resources());
    CHECK(!desk.resources().get(smoke).loading);
    CHECK(!desk.resources().get(smoke).pixelData.empty());
    CHECK(desk.resources().findByName<AudioClipAsset>("assets/audio/fire.wav"));
    CHECK(!desk.state.document.commands.isDirty());
    CHECK(table.find("assets/textures/smoke.png", "Color").has_value());
    CHECK(table.find("assets/audio/fire.wav", "").has_value());
    CHECK(lists(table.namesOf(AssetType::Texture), "assets/textures/smoke.png"));
    CHECK(lists(table.namesOf(AssetType::AudioClip), "assets/audio/fire.wav"));

    // The same bytes match the file already there. Other bytes under its name get a free name.
    bringIn(desk, away / "smoke.png");
    CHECK(countUnder(textures) == 1);
    writeText(away / "smoke.png", png(200));
    bringIn(desk, away / "smoke.png");
    CHECK(holds(textures / "smoke (2).png", png(200)));
    CHECK(holds(textures / "smoke.png", png(60)));
    CHECK(desk.resources().findByName<TextureAsset>("assets/textures/smoke (2).png"));
    CHECK(desk.said("The project has another smoke.png, so this one is beside it, as smoke (2).png"));

    writeText(away / "notes.txt", "a list");
    FileImport::importFiles({(away / "notes.txt").string(), away.string()}, desk.state);
    desk.runCook();
    CHECK(desk.said("notes.txt: not a model, an image, a sound or a font"));
    CHECK(desk.said("is not a file"));
    CHECK(!fs::exists(root / Roots::Folder::assets / "notes.txt"));

    // One is named from the project's root, as an import picks it, and one by a link, which Windows may refuse to make.
    const fs::path inside     = fs::path(Roots::Folder::assets) / "textures";
    std::vector<fs::path> own = {inside / "picked.png"};
    std::error_code refused;
    fs::create_directory_symlink(root, scratch() / "link", refused);
    if (!refused) own.push_back(scratch() / "link" / inside / "linked.png");
    for (const fs::path& file : own) {
        const std::string name = "assets/textures/" + file.filename().string();
        writeText(root / name, png(90));
        const int files = countUnder(textures);
        bringIn(desk, file);
        CHECK(desk.resources().findByName<TextureAsset>(name));
        CHECK(table.find(name, "Color").has_value());
        CHECK(countUnder(textures) == files);
    }
}

TEST("a font brought in is one of the project's fonts, so the game loads it too, as one step that undo takes back") {
    Bench bench;
    Desk& desk = bench.desk;
    openCookingProject();
    const fs::path away = scratch() / "downloads" / "title.ttf";
    writeText(away, readText(engineFont()));
    const std::string title = "assets/fonts/title.ttf";
    const std::vector<std::string>& fonts = desk.ec.frame.project.fonts;

    for (int time = 0; time < 2; ++time) {
        CHECK(!desk.said("is already imported"));
        bringIn(desk, away);
        CHECK(fonts == std::vector<std::string>{title});
        CHECK(uiFont(desk.resources(), title));
        CHECK(desk.state.document.commands.undoDepth() == 1u);
    }
    CHECK(desk.said("is already imported"));

    undo(desk.ec);
    CHECK(fonts.empty());
    CHECK(!uiFont(desk.resources(), title));
}

TEST("a dropped model comes in as one step with the files it names, and without what is missing, which is said") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    AssetFolder& table = AssetFolder::project();
    table.open();
    const fs::path away = scratch() / "downloads" / "kit";
    writeText(away / "tile.obj",
              "mtllib tile.mtl\nv 0 0 0\nv 1 0 0\nv 0 0 1\nvt 0 0\nvt 1 0\nvt 0 1\nvn 0 1 0\n"
              "usemtl stone\nf 1/1/1 3/3/1 2/2/1\n");
    writeText(away / "tile.mtl", "newmtl stone\nmap_Kd maps/stone.png\n");
    writeText(away / "maps" / "stone.png", png(60));

    ViewAim& aim = desk.state.shell.viewAim;
    aim.ray      = {{0.0f, 4.0f, 0.0f}, glm::normalize(glm::vec3(3.0f, -4.0f, 0.0f))};
    aim.focus    = 5.0f;
    aim.known    = true;
    bringIn(desk, away / "tile.obj");
    const fs::path folder = root / Roots::Folder::assets / "models" / "tile";
    CHECK(fs::exists(folder / "tile.obj"));
    CHECK(fs::exists(folder / "tile.mtl"));
    CHECK(holds(folder / "maps" / "stone.png", png(60)));
    const EntityId placed = desk.state.document.selection.active();
    REQUIRE(placed);
    CHECK_NEAR(desk.scene().get<Transform>(placed).position, glm::vec3(3.0f, 0.0f, 0.0f), 1e-4f);
    CHECK(desk.state.document.commands.undoDepth() == 1);
    undo(desk.ec);
    CHECK(!desk.scene().isAlive(placed));

    // Its picture has changed since, then the model itself.
    writeText(away / "maps" / "stone.png", png(90));
    bringIn(desk, away / "tile.obj");
    CHECK(holds(folder / "maps" / "stone.png", png(60)));
    CHECK(desk.said("1 file(s) that tile.obj names were not copied: the Console says why"));
    CHECK(countInLog("stone.png', which was not copied into the project: the project has another file there") == 1);
    writeText(away / "tile.obj",
              "mtllib tile.mtl\nv 0 0 0\nv 2 0 0\nv 0 0 1\nvt 0 0\nvt 1 0\nvt 0 1\nvn 0 1 0\n"
              "usemtl stone\nf 1/1/1 3/3/1 2/2/1\n");
    bringIn(desk, away / "tile.obj");
    CHECK(holds(folder.parent_path() / "tile (2)" / "maps" / "stone.png", png(90)));
    CHECK(desk.said("The project has another tile, so this one is beside it, as tile (2)"));

    const std::string mesh     = "assets/models/tile/tile.obj:mesh0";
    const std::string material = "assets/models/tile/tile.obj:mat0";
    CHECK(lists(table.namesOf(AssetType::Mesh), mesh));
    CHECK(lists(table.namesOf(AssetType::Material), material));
    table.saveChanges();
    table.open();
    const std::optional<TableRow> meshRow     = table.find(mesh, "");
    const std::optional<TableRow> materialRow = table.find(material, "");
    REQUIRE(meshRow);
    REQUIRE(materialRow);
    CHECK(meshRow->kind == AssetType::Mesh);
    CHECK(materialRow->kind == AssetType::Material);
    CHECK(fs::exists(table.cookedFile(meshRow->cooked)));
    CHECK(fs::exists(table.cookedFile(materialRow->cooked)));

    // An FBX only names its pictures, and most exporters leave them beside it.
    writeText(away / "crate.fbx", fbxText(boxFaces({0, 0, 0}, {1, 1, 1}), 0, "maps/crate.png"));
    writeText(away / "maps" / "crate.png", png(200));
    bringIn(desk, away / "crate.fbx");
    CHECK(holds(root / Roots::Folder::assets / "models" / "crate" / "maps" / "crate.png", png(200)));
    CHECK(desk.resources().findByName<TextureAsset>("assets/models/crate/maps/crate.png"));

    // One of its pictures is not there, one lies outside its folder, and its animation moves no bones.
    Gltf fan;
    fan.add("nodes", {{"name", "blades"}, {"mesh", addMesh(fan, boxFaces({0, 0, 0}, {1, 1, 1}))}});
    fan.add("scenes", {{"nodes", {0}}});
    fan.add("images", {{"uri", "gone.png"}});
    fan.add("images", {{"uri", "../shared.png"}});
    nlohmann::json samplers = nlohmann::json::array();
    samplers.push_back({{"input", fan.floats({0.0f, 1.0f})},
                        {"output", fan.vec3s({glm::vec3(0.0f), {0.0f, 1.0f, 0.0f}})}});
    fan.add("animations", {
        {"name", "rise"},
        {"samplers", samplers},
        {"channels", {{{"sampler", 0}, {"target", {{"node", 0}, {"path", "translation"}}}}}},
    });
    writeText(away / "fan.gltf", fan.text());
    writeText(away.parent_path() / "shared.png", png(60));
    const size_t steps = desk.state.document.commands.undoDepth();
    bringIn(desk, away / "fan.gltf");
    CHECK(desk.resources().findByName<MeshAsset>("assets/models/fan/fan.gltf:mesh0"));
    CHECK(desk.state.document.commands.undoDepth() == steps + 1);
    CHECK(desk.said("2 file(s) that fan.gltf names were not copied: the Console says why"));
    CHECK(countInLog("gone.png', which was not copied into the project: it is not there") == 1);
    CHECK(countInLog("shared.png', which was not copied into the project: it lies outside the model's folder") == 1);
    CHECK(desk.said("Some parts of assets/models/fan/fan.gltf did not cook: the Console says why"));
    CHECK(countInLog("fan.gltf:clip0: the file has no rig of its own") > 0);
    CHECK(!desk.said("Could not import"));
}

TEST("a dropped file of animations alone gets the one loaded rig that has its bones, and keeps a rig that its settings name") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    AssetFolder::project().open();
    const fs::path away = scratch() / "downloads";
    nlohmann::json door = parseJson(riggedGltf());
    door["nodes"][1]["name"] = "frame";
    door["nodes"][2]["name"] = "leaf";
    writeText(away / "door.gltf", door.dump());
    for (const char* rigged : {"bot.gltf", "twin.gltf"}) writeText(away / rigged, riggedGltf());
    for (const char* clips : {"sway.gltf", "bow.gltf"}) writeText(away / clips, motionGltf());
    const auto drop = [&](const char* file) { bringIn(desk, away / file); };
    const auto rigOf = [&](const char* clip) {
        const AnimationClipHandle loaded = desk.resources().findByName<AnimationClipAsset>(clip);
        return loaded ? desk.resources().get(loaded).skeleton : std::string();
    };

    // The door's rig has none of the bones, so it is not written into the settings.
    drop("door.gltf");
    drop("sway.gltf");
    CHECK(desk.said("Could not import assets/models/sway/sway.gltf: the Console says why"));
    CHECK(!fs::exists(root / "assets/models/sway/sway.gltf.import"));

    drop("bot.gltf");
    drop("sway.gltf");
    CHECK(rigOf("assets/models/sway/sway.gltf:clip0") == "assets/models/bot/bot.gltf:skeleton");
    CHECK(desk.said("Imported 1 clip(s)"));

    // Two rigs fit now, so only the settings can say which one.
    drop("twin.gltf");
    drop("bow.gltf");
    CHECK(desk.said("Could not import assets/models/bow/bow.gltf: the Console says why"));
    const fs::path    settings = root / "assets/models/bow/bow.gltf.import";
    const std::string byHand   = R"({"clips": {"clip0": {"rig": "assets/models/twin/twin.gltf:skeleton"}}})";
    writeText(settings, byHand);
    drop("bow.gltf");
    CHECK(rigOf("assets/models/bow/bow.gltf:clip0") == "assets/models/twin/twin.gltf:skeleton");
    CHECK(holds(settings, byHand));
}

TEST("a dropped model is placed only in the world it was dropped in, whatever opens or plays before its import ends") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Crates"})");
    ScriptModule module;
    const auto openIt = [&] {
        REQUIRE(ProjectController::open(desk.ec, module, root.string(), ProjectController::OpenKind::Requested));
    };
    openIt();
    dropModel(desk, "sled");
    openIt();
    std::string world = desk.sceneText();
    desk.runCook();
    CHECK(desk.sceneText() == world);
    CHECK(desk.state.document.commands.undoDepth() == 0);

    dropModel(desk, "crate");
    desk.open(sceneOfOne(root));
    world = desk.sceneText();
    desk.runCook();
    CHECK(cookedModel("crate"));
    CHECK(desk.sceneText() == world);
    CHECK(desk.state.document.commands.undoDepth() == 0);
    CHECK(desk.said("crate.obj is imported but not placed, because another scene was opened"));

    dropModel(desk, "barrel");
    desk.startPlay();
    const size_t playing = desk.scene().entityCount();
    desk.runCook();
    CHECK(cookedModel("barrel"));
    CHECK(desk.scene().entityCount() == playing);
    CHECK(desk.said("barrel.obj is imported but not placed, because the game is playing"));
    desk.stop();
    CHECK(desk.sceneText() == world);

    dropModel(desk, "chest");
    desk.runCook();
    CHECK(desk.state.document.commands.undoDepth() == 1);
}

TEST("an asset given to an entity is one step, and a pairing that does not fit is refused") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    AssetFolder::project().open();
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube, {});
    desk.state.document.commands.endGesture();
    const MaterialHandle brick = copyMaterial(
        resources,
        EngineDefaults::load<MaterialAsset>(EngineDefaults::MATERIAL, resources),
        "Brick"
    );
    const MaterialHandle was = scene.get<Mesh>(cube).material;
    const fs::path sound     = scratch() / "downloads" / "fire.wav";
    writeSound(sound);
    bringIn(desk, sound);
    const AudioClipHandle fire = resources.findByName<AudioClipAsset>("assets/audio/fire.wav");
    REQUIRE(fire);

    CHECK(assignsTo(AssetType::Material, scene, cube));
    assignAsset(desk.ec, cube, AssetType::Material, brick.key);
    CHECK(scene.get<Mesh>(cube).material == brick);

    // Every drop target asks assignsTo first, so assignAsset never gets a pairing that is refused.
    const EntityId speaker = createEntity(desk.ec, EntityKind::AudioSource, {});
    desk.state.document.commands.endGesture();
    CHECK(!assignsTo(AssetType::AudioClip, scene, cube));
    CHECK(!assignsTo(AssetType::Texture, scene, cube));
    CHECK(!assignsTo(AssetType::Material, scene, speaker));
    CHECK(assignsTo(AssetType::AudioClip, scene, speaker));
    assignAsset(desk.ec, speaker, AssetType::AudioClip, fire.key);
    CHECK(scene.get<AudioSource>(speaker).clip == fire);

    CHECK(desk.state.document.commands.undoDepth() == 4);
    undo(desk.ec);
    CHECK(!scene.get<AudioSource>(speaker).clip);
    undo(desk.ec);
    undo(desk.ec);
    CHECK(scene.get<Mesh>(cube).material == was);
}

TEST("the Assets window lists an asset once it is added or renamed, a prefab too, and a file read for two uses as one") {
    Bench bench;
    Desk& desk = bench.desk;
    ResourceManager& resources = desk.resources();
    openProject();
    Pointer pointer;
    AssetBrowserPanel panel;

    // The panel's words, from ImGui's log, and what it draws for its rail and tiles, whose counts and badges the log does not hold.
    struct Seen {
        std::string        words;
        std::vector<float> rail;
        std::vector<float> grid;
    };
    const auto drawnIn = [](const char* child) {
        std::vector<float> drawn;
        ImGui::BeginChild(child);
        for (const ImDrawVert& at : ImGui::GetWindowDrawList()->VtxBuffer) {
            drawn.insert(drawn.end(), {at.pos.x, at.pos.y, at.uv.x, at.uv.y});
        }
        ImGui::EndChild();
        return drawn;
    };
    const auto look = [&] {
        Seen seen;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            panel.draw(desk.ec);
            seen.words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
            seen.rail = drawnIn("##abRail");
            seen.grid = drawnIn("##abGrid");
        });
        return seen;
    };

    const auto openRow = [&](const char* label) {
        ImGuiID row = 0;
        pointer.frame([&] {
            panel.draw(desk.ec);
            ImGui::BeginChild("##abRail");
            ImGui::PushID(label);
            row = ImGui::GetID("##row");
            ImGui::PopID();
            ImGui::EndChild();
        });
        ImGui::ActivateItemByID(row);
    };
    openRow(kindOf(AssetType::Texture)->label);
    resources.add(texel(TextureUsage::Color, 50), "assets/textures/first.png");
    // A new panel counts one kind in each frame.
    for (size_t kind = 0; kind < static_cast<size_t>(AssetType::Count); ++kind) look();
    const Seen before = look();
    REQUIRE(before.words.find("first") != std::string::npos);
    const Seen still = look();
    REQUIRE(still.rail == before.rail);
    REQUIRE(still.grid == before.grid);

    const TextureHandle bricks = resources.add(texel(TextureUsage::Data, 200), "assets/textures/bricks.png");
    const Seen added = look();
    CHECK(added.words.find("bricks") != std::string::npos);
    CHECK(added.rail != before.rail);

    MaterialAsset wall;
    wall.normalTexture = bricks;
    resources.add(std::move(wall), "assets/materials/wall.material");
    const Seen bound = look();
    CHECK(bound.grid.size() > added.grid.size());
    CHECK(bound.rail != added.rail);

    resources.rename(bricks, "assets/textures/cobbles.png");
    const Seen renamed = look();
    CHECK(renamed.words.find("cobbles") != std::string::npos);
    CHECK(renamed.words.find("bricks") == std::string::npos);

    // A material that changes in each frame, as under a dragged slider, holds up no other kind's count.
    const MaterialHandle dragged = resources.findByName<MaterialAsset>("assets/materials/wall.material");
    REQUIRE(dragged);
    const auto drag = [&] {
        resources.edit(dragged).roughness *= 0.9f;
        resources.commit(dragged);
        return look();
    };
    const Seen uncounted = drag();
    resources.add(MeshAsset{}, "assets/crate.gltf:mesh0");
    Seen last;
    for (size_t kind = 0; kind < static_cast<size_t>(AssetType::Count); ++kind) last = drag();
    CHECK(last.rail != uncounted.rail);

    // The tile of a file read for two uses shows its color.
    const BrowserKind& textures = *kindOf(AssetType::Texture);
    const std::string bark  = "assets/textures/bark.png";
    const std::string bumps = "assets/textures/bumps.png";
    resources.add(texel(TextureUsage::Normal, 128), bark);
    const TextureHandle color  = resources.add(texel(TextureUsage::Color, 128), bark);
    const TextureHandle normal = resources.add(texel(TextureUsage::Normal, 128), bumps);
    for (const auto& [file, shown] : {std::pair{bark, color}, std::pair{bumps, normal}}) {
        std::vector<AssetRow> rows;
        listRows(textures, resources, {file}, file.c_str(), rows);
        REQUIRE(rows.size() == 1u);
        CHECK(rows[0].key == shown.key);
        CHECK(countRows(textures, resources, {file}, file.c_str()) == 1u);
    }

    openRow("Prefabs");
    CHECK(look().words.find("No prefabs yet") != std::string::npos);
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube, {});
    desk.state.document.commands.endGesture();
    REQUIRE(saveAsPrefab(desk.ec, crate));
    desk.state.document.commands.endGesture();
    const std::string saved = fs::path(listPrefabs().front()).stem().string();
    const Seen prefabs = look();
    CHECK(prefabs.words.find("No prefabs yet") == std::string::npos);
    CHECK(prefabs.words.find(saved) != std::string::npos);

    // Loading a world drops the meshes that it does not use, and the prefab's tile brings its own back.
    const MeshHandle cube   = desk.scene().get<Mesh>(crate).mesh;
    const std::string shape = resources.get(cube).name();
    resources.remove(cube);
    look();
    CHECK(resources.findByName<MeshAsset>(shape));
}

TEST("an asset in use is never deleted, and one nothing uses goes with the history that could name it") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    ResourceManager& resources = desk.resources();
    Scene& scene = desk.scene();
    SkySettings& sky = scene.environment().sky;
    // The bark is read for two uses, and what uses either read uses both.
    const std::string bark     = "assets/textures/bark.png";
    const std::string dusk     = "assets/textures/dusk.hdr";
    const std::string script   = "assets/fonts/script.ttf";
    const TextureHandle normal = resources.add(texel(TextureUsage::Normal, 128), bark);
    const TextureHandle color  = resources.add(texel(TextureUsage::Color, 128), bark);
    const TextureHandle image  = resources.add(texel(textureUseOf(sky, "hdrPath").usage, 128), dusk);
    const FontHandle lettered  = resources.add(FontAsset{}, script);
    MaterialAsset rough;
    rough.normalTexture = normal;
    const MaterialHandle used  = resources.add(std::move(rough), "test:used");
    const MaterialHandle loose = resources.add(MaterialAsset{}, "test:loose");
    REQUIRE(color.key != normal.key);
    CHECK(!AssetUse::isUsed(AssetType::Material, used.key, scene, resources));
    CHECK(!AssetUse::isUsed(AssetType::Texture, image.key, scene, resources));
    CHECK(!AssetUse::isUsed(AssetType::Font, lettered.key, scene, resources));

    const EntityId holder = createEntity(desk.ec, EntityKind::Empty, {});
    Mesh drawn;
    drawn.material = used;
    scene.add(holder, drawn);
    scene.add(holder, UIText{}).font = script;
    sky.hdrPath = dusk;
    const std::pair<AssetType, StorageIndex> named[] = {
        {AssetType::Material, used.key},
        {AssetType::Texture,  normal.key},
        {AssetType::Texture,  color.key},
        {AssetType::Texture,  image.key},
        {AssetType::Font,     lettered.key},
    };
    std::vector<std::string> unused;
    for (const auto& [type, key] : named) {
        const bool listed = desk.assetUsers.of(desk.ec, type).isUsed(key.index);
        if (!listed || !AssetUse::isUsed(type, key, scene, resources)) unused.push_back(resources.nameOf(type, key));
    }
    CHECK(unused == std::vector<std::string>{});
    UIImage shown;
    shown.texture = color;
    scene.add(holder, shown);
    const std::vector<EntityId> users = {holder};
    CHECK(AssetUse::usersOf(AssetType::Font, lettered.key, scene, resources) == users);
    CHECK(AssetUse::usersOf(AssetType::Texture, normal.key, scene, resources) == users);
    CHECK(AssetUse::usersOf(AssetType::Texture, color.key, scene, resources) == users);

    REQUIRE(desk.state.document.commands.undoDepth() == 1u);
    if (!Vkm::Log::ASSERTS) {
        CHECK(!deleteAsset(desk.ec, AssetType::Material, used.key));
        CHECK(desk.said("In use: not deleted"));
    } else {
        CHECK(inChild([&] { deleteAsset(desk.ec, AssetType::Material, used.key); }) == Ended::Stopped);
    }
    CHECK(resources.isAlive(used));
    CHECK(desk.state.document.commands.undoDepth() == 1u);

    CHECK(deleteAsset(desk.ec, AssetType::Material, loose.key));
    CHECK(!resources.isAlive(loose));
    CHECK(resources.isAlive(used));
    CHECK(desk.state.document.commands.undoDepth() == 0u);
}

// How the asset browser lists assets and handles files dropped on the editor, and assets given to entities.

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <system_error>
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
#include "chrome/dialog/model_import_dialog.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/name.h"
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

AudioClipHandle toneClip(ResourceManager& resources, const char* name) {
    AudioClipAsset clip;
    REQUIRE(Vkm::Audio::Clip::make(48000, 1, std::vector<int16_t>(48000, 1000), clip) == "");
    return resources.add(std::move(clip), name);
}

int voicesHeard(Vkm::Audio::Device& device) {
    int heard = 0;
    for (Vkm::Audio::VoiceId voice = 1; voice < 32; ++voice) heard += device.isVoiceActive(voice);
    return heard;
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

TEST("a file dropped from outside the project is queued on the editor's cook, copied into its assets and cooked into its table, once, and lands on the frame cooked") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    AssetFolder& table = AssetFolder::project();
    table.open();
    const fs::path away = scratch() / "downloads";
    writeText(away / "smoke.png", png(60));
    writeSound(away / "fire.wav");

    FileImport::importFiles({(away / "smoke.png").string(), (away / "fire.wav").string()}, desk.state);
    // Nothing of the import lands until the frame takes it.
    CHECK(!desk.resources().findByName<TextureAsset>("assets/textures/smoke.png"));
    desk.runCook();
    const fs::path picture = root / Roots::Folder::assets / "textures" / "smoke.png";
    const fs::path sound   = root / Roots::Folder::assets / "audio" / "fire.wav";
    CHECK(holds(picture, readText(away / "smoke.png")));
    CHECK(holds(sound, readText(away / "fire.wav")));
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
    FileImport::importFiles({(away / "smoke.png").string()}, desk.state);
    desk.runCook();
    CHECK(countUnder(root / Roots::Folder::assets / "textures") == 1);
    writeText(away / "smoke.png", png(200));
    FileImport::importFiles({(away / "smoke.png").string()}, desk.state);
    desk.runCook();
    CHECK(holds(root / Roots::Folder::assets / "textures" / "smoke (2).png", png(200)));
    CHECK(holds(picture, png(60)));
    CHECK(desk.resources().findByName<TextureAsset>("assets/textures/smoke (2).png"));

    writeText(away / "notes.txt", "a list");
    FileImport::importFiles({(away / "notes.txt").string(), away.string()}, desk.state);
    desk.runCook();
    CHECK(desk.said("notes.txt: not a model, an image, a sound or a font"));
    CHECK(desk.said("is not a file"));
    CHECK(!fs::exists(root / Roots::Folder::assets / "notes.txt"));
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
        FileImport::importFiles({away.string()}, desk.state);
        desk.runCook();
        CHECK(fonts == std::vector<std::string>{title});
        CHECK(uiFont(desk.resources(), title));
        CHECK(desk.state.document.commands.undoDepth() == 1u);
    }
    CHECK(desk.said("is already imported"));

    undo(desk.ec);
    CHECK(fonts.empty());
    CHECK(!uiFont(desk.resources(), title));
}

TEST("a file an import picks, named from the project's root, comes in as one dropped does, and so does the project's own dropped by a link to it") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    AssetFolder::project().open();
    fs::create_directories(root / Roots::Folder::assets / "textures");
    writeText(root / Roots::Folder::assets / "textures" / "picked.png", png(90));

    FileImport::importFiles({"assets/textures/picked.png"}, desk.state);
    desk.runCook();
    CHECK(desk.resources().findByName<TextureAsset>("assets/textures/picked.png"));
    CHECK(AssetFolder::project().find("assets/textures/picked.png", "Color").has_value());
    CHECK(countUnder(root / Roots::Folder::assets / "textures") == 1);

    // Windows may refuse to make a link.
    std::error_code ec;
    const fs::path link = scratch() / "link";
    fs::create_directory_symlink(root, link, ec);
    if (ec) return;
    writeText(root / Roots::Folder::assets / "textures" / "linked.png", png(60));
    FileImport::importFiles({(link / Roots::Folder::assets / "textures" / "linked.png").string()}, desk.state);
    desk.runCook();
    CHECK(desk.resources().findByName<TextureAsset>("assets/textures/linked.png"));
    CHECK(countUnder(root / Roots::Folder::assets / "textures") == 2);
}

TEST("a dropped model comes into a folder of its own with the files it names, its parts in the table, placed as one step") {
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

    FileImport::importFiles({(away / "tile.obj").string()}, desk.state);
    desk.runCook();

    const fs::path folder = root / Roots::Folder::assets / "models" / "tile";
    CHECK(fs::exists(folder / "tile.obj"));
    CHECK(fs::exists(folder / "tile.mtl"));
    CHECK(holds(folder / "maps" / "stone.png", png(60)));
    const EntityId placed = desk.state.document.selection.active();
    REQUIRE(placed);
    CHECK(desk.state.document.commands.undoDepth() == 1);
    undo(desk.ec);
    CHECK(!desk.scene().isAlive(placed));

    const std::string mesh     = "assets/models/tile/tile.obj:mesh0";
    const std::string material = "assets/models/tile/tile.obj:mat0";
    CHECK(lists(table.namesOf(AssetType::Mesh), mesh));
    CHECK(lists(table.namesOf(AssetType::Material), material));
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
    FileImport::importFiles({(away / "crate.fbx").string()}, desk.state);
    desk.runCook();
    CHECK(holds(root / Roots::Folder::assets / "models" / "crate" / "maps" / "crate.png", png(200)));
    CHECK(desk.resources().findByName<TextureAsset>("assets/models/crate/maps/crate.png"));
}

TEST("a dropped model whose animation moves no bones is placed without it, and a toast says that a part is missing") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    AssetFolder::project().open();
    Gltf gltf;
    gltf.add("nodes", {{"name", "blades"}, {"mesh", addMesh(gltf, boxFaces({0, 0, 0}, {1, 1, 1}))}});
    gltf.add("scenes", {{"nodes", {0}}});
    nlohmann::json samplers = nlohmann::json::array();
    samplers.push_back({{"input", gltf.floats({0.0f, 1.0f})},
                        {"output", gltf.vec3s({glm::vec3(0.0f), {0.0f, 1.0f, 0.0f}})}});
    gltf.add("animations", {
        {"name", "rise"},
        {"samplers", samplers},
        {"channels", {{{"sampler", 0}, {"target", {{"node", 0}, {"path", "translation"}}}}}},
    });
    const fs::path file = scratch() / "downloads" / "fan.gltf";
    writeText(file, gltf.text());

    FileImport::importFiles({file.string()}, desk.state);
    desk.runCook();
    CHECK(desk.resources().findByName<MeshAsset>("assets/models/fan/fan.gltf:mesh0"));
    CHECK(desk.state.document.selection.active());
    CHECK(desk.state.document.commands.undoDepth() == 1);
    CHECK(desk.said("Some parts of assets/models/fan/fan.gltf did not cook: the Console says why"));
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
    const auto drop = [&](const char* file) {
        FileImport::importFiles({(away / file).string()}, desk.state);
        desk.runCook();
    };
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

TEST("a dropped model is placed in the world it was dropped in, and not in another opened before its import ends") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    dropModel(desk, "crate");
    desk.open(sceneOfOne(root));
    const std::string opened = desk.sceneText();
    desk.runCook();
    CHECK(cookedModel("crate"));
    CHECK(desk.sceneText() == opened);
    CHECK(desk.state.document.commands.undoDepth() == 0);
    CHECK(desk.said("crate.obj is imported but not placed, because another scene was opened"));

    dropModel(desk, "chest");
    desk.runCook();
    CHECK(desk.state.document.commands.undoDepth() == 1);
}

TEST("a dropped model is not placed while the game plays, nor in the world that Stop brings back") {
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(sceneOfOne(openProject()));
    const std::string authored = desk.sceneText();
    dropModel(desk, "barrel");
    desk.startPlay();
    const size_t playing = desk.scene().entityCount();
    desk.runCook();
    CHECK(cookedModel("barrel"));
    CHECK(desk.scene().entityCount() == playing);
    CHECK(desk.said("barrel.obj is imported but not placed, because the game is playing"));
    desk.stop();
    CHECK(desk.sceneText() == authored);
}

TEST("a dropped model is not placed in its project opened again before its import ends") {
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Crates"})");
    ScriptModule module;
    REQUIRE(ProjectController::open(desk.ec, module, root.string(), ProjectController::OpenKind::Requested));
    dropModel(desk, "crate");
    REQUIRE(ProjectController::open(desk.ec, module, root.string(), ProjectController::OpenKind::Requested));
    const std::string opened = desk.sceneText();
    desk.runCook();
    CHECK(desk.sceneText() == opened);
    CHECK(desk.state.document.commands.undoDepth() == 0);
}

TEST("an asset given to an entity is one step, and a pairing that does not fit is refused") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    AssetFolder::project().open();
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    const MaterialHandle brick = copyMaterial(
        resources,
        EngineDefaults::load<MaterialAsset>(EngineDefaults::MATERIAL, resources),
        "Brick"
    );
    const MaterialHandle was = scene.get<Mesh>(cube).material;
    const fs::path sound     = scratch() / "downloads" / "fire.wav";
    writeSound(sound);
    FileImport::importFiles({sound.string()}, desk.state);
    desk.runCook();
    const AudioClipHandle fire = resources.findByName<AudioClipAsset>("assets/audio/fire.wav");
    REQUIRE(fire);

    CHECK(assignsTo(AssetType::Material, scene, cube));
    assignAsset(desk.ec, cube, AssetType::Material, brick.key);
    CHECK(scene.get<Mesh>(cube).material == brick);

    // Every drop target asks assignsTo first, so assignAsset never gets a pairing that is refused.
    const EntityId speaker = createEntity(desk.ec, EntityKind::AudioSource);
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

TEST("an asset of the table whose file is gone is tried again by the next gesture, not each frame of one") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    // Neither its file nor its cooked file is there to load it from.
    const std::string gone = "assets/models/gone.glb:mesh0";
    AssetFolder& table     = AssetFolder::project();
    table.open();
    const std::vector<std::string> inputs = {"assets/models/gone.glb", "assets/models/gone.glb.import"};
    table.addRows({{gone, {}, AssetType::Mesh, 1, inputs}}, {});
    Pointer pointer;
    AssetBrowserPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID meshes = 0;
    pointer.frame([&] {
        draw();
        ImGui::BeginChild("##abRail");
        ImGui::PushID(kindOf(AssetType::Mesh)->label);
        meshes = ImGui::GetID("##row");
        ImGui::PopID();
        ImGui::EndChild();
    });
    ImGui::ActivateItemByID(meshes);
    pointer.frame(draw);

    // Its menu lives inside the tile.
    const auto inTile = [&](const auto& then) {
        ImGui::BeginChild("##abGrid");
        ImGui::PushID(gone.c_str());
        then();
        ImGui::PopID();
        ImGui::EndChild();
    };
    // Open the tile's menu, as a right click does, then click its Load.
    const auto load = [&] {
        pointer.frame([&] {
            draw();
            inTile([] { ImGui::OpenPopupEx(ImGui::GetID("##tilectx")); });
        });
        ImGuiID item = 0;
        pointer.frame([&] {
            draw();
            inTile([&] {
                if (!ImGui::BeginPopup("##tilectx")) return;
                item = ImGui::GetID("Load");
                ImGui::EndPopup();
            });
        });
        REQUIRE(item != 0);
        ImGui::ActivateItemByID(item);
        pointer.frame(draw);
    };

    load();
    desk.state.shell.toasts.push(ToastKind::Info, "between the two");
    load();
    const std::vector<std::string> said = desk.sayings();
    CHECK(std::count(said.begin(), said.end(), "Could not load " + gone) == 2);
}

TEST("an asset added is in the browser's rail and grid at once, a material's maps are badged as it is, and a renamed one is listed by its new name, with nothing committed") {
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

    ImGuiID textures = 0;
    pointer.frame([&] {
        panel.draw(desk.ec);
        ImGui::BeginChild("##abRail");
        ImGui::PushID(kindOf(AssetType::Texture)->label);
        textures = ImGui::GetID("##row");
        ImGui::PopID();
        ImGui::EndChild();
    });
    ImGui::ActivateItemByID(textures);
    const auto picture = [](uint8_t shade) {
        TextureAsset texture;
        texture.params.width = texture.params.height = 1;
        texture.pixelData.assign(4, shade);
        return texture;
    };
    resources.add(picture(50), "assets/textures/first.png");
    // A new panel counts one kind in each frame.
    for (size_t kind = 0; kind < static_cast<size_t>(AssetType::Count); ++kind) look();
    const Seen before = look();
    REQUIRE(before.words.find("first") != std::string::npos);
    const Seen still = look();
    REQUIRE(still.rail == before.rail);
    REQUIRE(still.grid == before.grid);

    const TextureHandle bricks = resources.add(picture(200), "assets/textures/bricks.png");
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
}

TEST("in a narrow Assets window every control of the toolbar is there, on lines of its own where one does not hold them") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    AssetBrowserPanel panel;
    ImGuiID materials   = 0;
    ImGuiID controls[4] = {};
    const auto draw = [&] {
        ImGui::BeginChild("narrow", ImVec2(420.0f, 400.0f));
        panel.draw(desk.ec);
        const char* const names[] = {"New", "From Folder...", "Unused", "##tileSize"};
        for (int i = 0; i < 4; ++i) controls[i] = ImGui::GetID(names[i]);
        ImGui::BeginChild("##abRail");
        ImGui::PushID("Materials");
        materials = ImGui::GetID("##row");
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::EndChild();
    // A material that changes in each frame, as under a dragged slider, holds up no other kind's count.
    const MaterialHandle dragged = resources.findByName<MaterialAsset>("assets/materials/wall.material");
    REQUIRE(dragged);
    const auto drag = [&] {
        resources.edit(dragged).roughness *= 0.9f;
        resources.commit(dragged);
        return look();
    };
    pointer.frame(draw);
    ImGui::ActivateItemByID(materials);
    pointer.frame(draw);

    std::set<ImGuiID> met;
    for (float y = 0.0f; y < 160.0f; y += 6.0f) {
        for (float x = 0.0f; x < 420.0f; x += 6.0f) {
            pointer.moveTo({x, y});
            pointer.frame(draw);
            met.insert(ImGui::GetCurrentContext()->HoveredId);
        }
    }
    for (const ImGuiID control : controls) CHECK(met.count(control) == 1);
}

TEST("a kind of asset with nothing yet says so, and its verb is the empty state's action") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    AssetBrowserPanel panel;
    ModelImportDialog models;
    const auto draw = [&] {
        panel.draw(desk.ec);
        models.draw(desk.state);
    };

    struct Import {
        const char* kind;
        const char* picker;
    };
    for (const Import asked : {
        Import{"Textures", "Import Texture"},
        Import{"Meshes", "Import Model"},
        Import{"Sounds", "Import Sound"},
        Import{"Fonts", "Import Font"},
    }) {
        ImGuiID row = 0;
        pointer.frame([&] {
            draw();
            ImGui::BeginChild("##abRail");
            ImGui::PushID(asked.kind);
            row = ImGui::GetID("##row");
            ImGui::PopID();
            ImGui::EndChild();
        });
        ImGui::ActivateItemByID(row);
        pointer.frame(draw);

        // The Import... of the empty state, inside the grid, not the one in the toolbar.
        ImGuiID import = 0;
        pointer.frame([&] {
            draw();
            ImGui::BeginChild("##abGrid");
            import = ImGui::GetID("Import...");
            ImGui::EndChild();
        });
        ImGui::ActivateItemByID(import);
        pointer.frame(draw);
        pointer.frame(draw);

        const ImGuiWindow* picker = ImGui::FindWindowByName(asked.picker);
        REQUIRE(picker != nullptr);
        CHECK(picker->Active);
        for (const bool down : {true, false}) {
            pointer.key(ImGuiKey_Escape, down);
            pointer.frame(draw);
        }
        CHECK(!picker->Active);
    }
    const Seen uncounted = drag();
    resources.add(MeshAsset{}, "assets/crate.gltf:mesh0");
    Seen last;
    for (size_t kind = 0; kind < static_cast<size_t>(AssetType::Count); ++kind) last = drag();
    CHECK(last.rail != uncounted.rail);
}

TEST("the Assets window's Prefabs row lists the project's prefabs, and one saved since") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    AssetBrowserPanel panel;
    const auto said = [&] {
        std::string words;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            panel.draw(desk.ec);
            words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return words;
    };

    ImGuiID prefabs = 0;
    pointer.frame([&] {
        panel.draw(desk.ec);
        ImGui::BeginChild("##abRail");
        ImGui::PushID("Prefabs");
        prefabs = ImGui::GetID("##row");
        ImGui::PopID();
        ImGui::EndChild();
    });
    ImGui::ActivateItemByID(prefabs);
    CHECK(said().find("No prefabs yet") != std::string::npos);

    const EntityId crate = EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube);
    desk.state.document.commands.endGesture();
    REQUIRE(EditorActions::saveAsPrefab(desk.ec, crate));
    const std::string after = said();
    CHECK(after.find("No prefabs yet") == std::string::npos);
    const std::string saved = std::filesystem::path(EditorActions::listPrefabs().front()).stem().string();
    CHECK(after.find(saved) != std::string::npos);

    // The resource graph lets go of a mesh, as when loading a world drops what that world does not use. The mesh is there again for the tile's next frame.
    const MeshHandle cube   = desk.scene().get<Mesh>(crate).mesh;
    const std::string shape = desk.resources().get(cube).name();
    desk.resources().remove(cube);
    said();
    CHECK(desk.resources().findByName<MeshAsset>(shape));
}

TEST("a prefab's tile has the file items of an asset's, and Delete File asks about its file") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    const EntityId crate = EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube);
    desk.state.document.commands.endGesture();
    REQUIRE(EditorActions::saveAsPrefab(desk.ec, crate));
    EditorActions::deleteEntity(desk.scene(), desk.state, crate);
    desk.state.document.commands.endGesture();
    const std::string path = EditorActions::listPrefabs().front();
    Pointer pointer;
    AssetBrowserPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID prefabs = 0;
    pointer.frame([&] {
        draw();
        ImGui::BeginChild("##abRail");
        ImGui::PushID("Prefabs");
        prefabs = ImGui::GetID("##row");
        ImGui::PopID();
        ImGui::EndChild();
    });
    ImGui::ActivateItemByID(prefabs);
    pointer.frame(draw);

    const auto inTile = [&](const auto& then) {
        ImGui::BeginChild("##abGrid");
        ImGui::PushID(path.c_str());
        then();
        ImGui::PopID();
        ImGui::EndChild();
    };
    pointer.frame([&] {
        draw();
        inTile([] { ImGui::OpenPopupEx(ImGui::GetID("##tilectx")); });
    });
    ImGuiID item = 0;
    pointer.frame([&] {
        draw();
        inTile([&] {
            if (!ImGui::BeginPopup("##tilectx")) return;
            item = ImGui::GetID("Delete File...");
            ImGui::EndPopup();
        });
    });
    REQUIRE(item != 0);
    ImGui::ActivateItemByID(item);
    pointer.frame(draw);
    // The dialog shows once ImGui has measured it.
    pointer.frame(draw);
    std::string words;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        draw();
        words = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    CHECK(words.find("Delete the file '" + path + "'?") != std::string::npos);
}

TEST("a sound auditioned on its tile stops when an Audio Source's card plays one: one is heard at a time") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Vkm::Audio::Device& device = bench.audio->device();
    REQUIRE(device.openOffline(48000, 2));
    toneClip(desk.resources(), "sfx:tile");
    AudioSource source;
    source.clip = toneClip(desk.resources(), "sfx:card");
    const EntityId speaker = desk.scene().createEntity();
    desk.scene().add(speaker, source);
    desk.state.document.selection.select(speaker);

    Pointer pointer;
    AssetBrowserPanel browser;
    InspectorPanel inspector;
    const auto pressInside = [&](const auto& draw, const auto& reach) {
        ImGuiID button = 0;
        pointer.frame([&] {
            draw();
            button = reach();
        });
        REQUIRE(button != 0);
        ImGui::ActivateItemByID(button);
        pointer.frame(draw);
    };
    const auto drawBrowser = [&] { browser.draw(desk.ec); };

    pressInside(drawBrowser, [] {
        ImGui::BeginChild("##abRail");
        ImGui::PushID(kindOf(AssetType::AudioClip)->label);
        const ImGuiID row = ImGui::GetID("##row");
        ImGui::PopID();
        ImGui::EndChild();
        return row;
    });
    // Play shows only while the pointer is on its tile, so move along the row until it is on this tile's face.
    ImGuiID face = 0;
    ImVec2  row;
    pointer.frame([&] {
        drawBrowser();
        ImGui::BeginChild("##abGrid");
        ImGui::PushID("sfx:tile");
        face = ImHashStr("##face", 0, ImGui::GetID("tile"));
        ImGui::PopID();
        row = ImGui::GetCurrentWindow()->DC.CursorStartPos;
        ImGui::EndChild();
    });
    const auto hovered = [] { return ImGui::GetCurrentContext()->HoveredId; };
    for (float x = row.x + 2.0f; x < row.x + 600.0f && hovered() != face; x += 8.0f) {
        pointer.moveTo({x, row.y + 12.0f});
        pointer.frame(drawBrowser);
    }
    REQUIRE(hovered() == face);
    pressInside(drawBrowser, [] {
        ImGui::BeginChild("##abGrid");
        ImGui::PushID("sfx:tile");
        const ImGuiID play = ImGui::GetID("###abSndPlay");
        ImGui::PopID();
        ImGui::EndChild();
        return play;
    });
    REQUIRE(voicesHeard(device) == 1);

    pressInside([&] { inspector.draw(desk.ec); }, [] {
        ImGui::PushID("Audio Source");
        const ImGuiID play = ImGui::GetID("###auditionPlay");
        ImGui::PopID();
        return play;
    });
    CHECK(voicesHeard(device) == 1);
    device.close();
}

TEST("an asset in use is never deleted, and one nothing uses goes with the history that could name it") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    ResourceManager& resources = desk.resources();
    const MaterialHandle used  = resources.add(MaterialAsset{}, "test:used");
    const MaterialHandle loose = resources.add(MaterialAsset{}, "test:loose");
    Mesh drawn;
    drawn.material = used;
    const EntityId holder = createEntity(desk.ec, EntityKind::Empty);
    desk.scene().add(holder, drawn);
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

TEST("the sky's image and a text's font, which are named by text alone, are in use") {
    Bench bench;
    Desk& desk = bench.desk;
    ResourceManager& resources = desk.resources();
    Scene& scene = desk.scene();
    SkySettings& sky = scene.environment().sky;
    TextureAsset image;
    image.params.width          = image.params.height = 1;
    image.params.internalFormat = inferInternalFormat(4, textureUseOf(sky, "hdrPath").usage);
    image.pixelData.assign(texelBytes(image.params.internalFormat), 128);
    const std::string dusk   = "assets/textures/dusk.hdr";
    const std::string script = "assets/fonts/script.ttf";
    const TextureHandle painted = resources.add(std::move(image), dusk);
    const FontHandle lettered = resources.add(FontAsset{}, script);
    const EntityId sign = createEntity(desk.ec, EntityKind::Empty);
    scene.add(sign, UIText{});
    CHECK(!AssetUse::isUsed(AssetType::Texture, painted.key, scene, resources));
    CHECK(!AssetUse::isUsed(AssetType::Font, lettered.key, scene, resources));

    sky.hdrPath = dusk;
    scene.get<UIText>(sign).font = script;
    CHECK(AssetUse::isUsed(AssetType::Texture, painted.key, scene, resources));
    CHECK(AssetUse::isUsed(AssetType::Font, lettered.key, scene, resources));
    CHECK(AssetUse::usersOf(AssetType::Font, lettered.key, scene, resources) == std::vector<EntityId>{sign});
}

TEST("a file read for two uses is one tile in the Assets window, its color's, and what uses either read uses both") {
    Bench bench;
    Desk& desk = bench.desk;
    ResourceManager& resources = desk.resources();
    const auto picture = [](TextureUsage usage) {
        TextureAsset texture;
        texture.params.width          = texture.params.height = 1;
        texture.params.internalFormat = inferInternalFormat(4, usage);
        texture.pixelData.assign(texelBytes(texture.params.internalFormat), 128);
        return texture;
    };
    const std::string file     = "assets/textures/bark.png";
    const TextureHandle normal = resources.add(picture(TextureUsage::Normal), file);
    const TextureHandle color  = resources.add(picture(TextureUsage::Color), file);
    REQUIRE(color.key != normal.key);
    std::vector<AssetRow> rows;
    listRows(*kindOf(AssetType::Texture), resources, {file}, "", rows);
    REQUIRE(rows.size() == 1u);
    CHECK(rows[0].key == color.key);
    CHECK(countRows(*kindOf(AssetType::Texture), resources, {file}, "") == 1u);

    // A name finds only what is read as color.
    const std::string bumps = "assets/textures/bumps.png";
    resources.add(picture(TextureUsage::Normal), bumps);
    listRows(*kindOf(AssetType::Texture), resources, {file, bumps}, "", rows);
    CHECK(rows.size() == 2u);
    CHECK(std::all_of(rows.begin(), rows.end(), [](const AssetRow& row) { return row.loaded; }));
    CHECK(countRows(*kindOf(AssetType::Texture), resources, {file, bumps}, "") == 2u);

    MaterialAsset bark;
    bark.normalTexture = normal;
    const MaterialHandle material = resources.add(std::move(bark), "test:bark");
    const EntityId holder = EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Empty);
    Mesh drawn;
    drawn.material = material;
    desk.scene().add(holder, drawn);
    desk.state.document.commands.endGesture();
    const AssetUsers::Kind& users = desk.assetUsers.of(desk.ec, AssetType::Texture);
    CHECK(users.isUsed(normal.key.index));
    CHECK(users.isUsed(color.key.index));
    CHECK(AssetUse::isUsed(AssetType::Texture, color.key, desk.scene(), resources));

    UIImage shown;
    shown.texture = color;
    desk.scene().add(holder, shown);
    for (const TextureHandle read : {normal, color}) {
        const std::vector<EntityId> named = AssetUse::usersOf(AssetType::Texture, read.key, desk.scene(), resources);
        CHECK(named == std::vector<EntityId>{holder});
    }
}

TEST("an asset that is loaded and in the project's library is one tile, the loaded one") {
    ResourceManager resources;
    std::vector<std::string> library;
    for (int i = 0; i < 64; ++i) {
        library.push_back("assets/materials/look" + std::to_string(i) + ".material");
        resources.add(MaterialAsset{}, library.back());
    }
    std::vector<AssetRow> rows;
    listRows(*kindOf(AssetType::Material), resources, library, "", rows);
    CHECK(rows.size() == library.size());
    CHECK(std::all_of(rows.begin(), rows.end(), [](const AssetRow& row) { return row.loaded; }));
}

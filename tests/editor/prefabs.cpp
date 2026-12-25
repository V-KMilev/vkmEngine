// The prefab workflow: Save as Prefab, Apply, Revert All, Unpack, and the file renamed and deleted.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "actions/asset_actions.h"
#include "actions/clipboard_actions.h"
#include "actions/component_actions.h"
#include "actions/copy_parent.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "actions/prefab_actions.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/light/light.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/script/script_component.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "entity_clipboard.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "io/scene/prefab_ref.h"
#include "io/scene/scene_serializer.h"
#include "panels/inspector/inspector_panel.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "session/asset/asset_writes.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"
#include "undo/component_edit.h"
#include "undo/prefab_overrides.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

namespace EditorPrefabs {

class Lamplighter : public Vkm::Engine::Behavior<Lamplighter> {
    public:
        Vkm::Engine::PrefabRef lamp;
};

} // namespace EditorPrefabs

VKM_BEHAVIOR(::EditorPrefabs::Lamplighter)
    VKM_F(lamp, "The lamp it puts up")
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;

namespace {

void rename(Desk& desk, EntityId id, const char* name) {
    {
        EditScope<Name> named(desk.ec, id, "Rename");
        *named = makeName(name);
    }
    desk.state.document.commands.endGesture();
}

EntityId makeLamp(Desk& desk, const char* name) {
    const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight);
    rename(desk, lamp, name);
    createEntity(desk.ec, EntityKind::Sphere, lamp);
    desk.state.document.commands.endGesture();
    return lamp;
}

void setIntensity(Desk& desk, EntityId id, float intensity) {
    {
        EditScope<Light> light(desk.ec, id, "Edit Light");
        light->intensity = intensity;
    }
    desk.state.document.commands.endGesture();
}

const glm::vec3 RED(1.0f, 0.0f, 0.0f);

void turnRed(Desk& desk, EntityId lamp) {
    {
        EditScope<Light> light(desk.ec, lamp, "Edit Light");
        light->color = RED;
    }
    desk.state.document.commands.endGesture();
}

EntityId placeLamp(Desk& desk, const glm::vec3& at) {
    const EntityId placed = placePrefab(desk.ec, "prefabs/Lamp.json", at);
    REQUIRE(placed);
    desk.state.document.commands.endGesture();
    return placed;
}

EntityId bulbOf(const Scene& scene, EntityId lamp) {
    const Hierarchy* node = scene.tryGet<Hierarchy>(lamp);
    return node ? node->firstChild() : EntityId{};
}

// The editor makes no entity inside an instance, so this puts one there itself, for the next save to write.
EntityId giveShade(Scene& scene, EntityId lamp) {
    const EntityId shade = scene.createEntity();
    scene.add(shade, Transform{});
    HierarchyOperations::setParent(scene, shade, lamp);
    return shade;
}

EntityId partOf(const Scene& scene, EntityId instance, uint32_t uid) {
    const Prefab::BuiltSlots slots = Prefab::builtSlotsOf(scene, instance);
    const auto slot = slots.find(uid);
    return slot != slots.end() ? scene.liveAt(slot->second) : EntityId{};
}

// It reads well, and still no instance can be built from it.
std::string misread(const std::string& prefab) {
    nlohmann::json doc = nlohmann::json::parse(prefab);
    doc["entities"][0]["components"]["Light"]["radius"] = "wide";
    return doc.dump();
}

struct Reopened {
    Scene           scene;
    ResourceManager resources;

    explicit Reopened(Desk& desk, const std::filesystem::path& file) {
        REQUIRE(SceneSerializer::save(desk.scene(), desk.resources(), file.string()));
        REQUIRE(SceneSerializer::load(scene, resources, file.string()));
    }

    float intensityOf(const char* name) {
        float found = -1.0f;
        scene.forEach<Name, Light>([&](EntityId, const Name& n, const Light& light) {
            if (std::string(n.value) == name) found = light.intensity;
        });
        return found;
    }
};

} // namespace

TEST("Save as Prefab writes the subtree and makes it an instance, and another of its name takes a free one") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const EntityId stray = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    const EntityId lamp = makeLamp(desk, "Lamp");
    const EntityId twin = makeLamp(desk, "Lamp");

    REQUIRE(saveAsPrefab(desk.ec, lamp));
    REQUIRE(desk.scene().has<PrefabInstance>(lamp));
    CHECK(desk.scene().get<PrefabInstance>(lamp).source == "prefabs/Lamp.json");
    CHECK(std::filesystem::exists(root / Roots::Folder::prefabs / "Lamp.json"));
    const std::string first = readText(root / Roots::Folder::prefabs / "Lamp.json");

    REQUIRE(saveAsPrefab(desk.ec, twin));
    CHECK(desk.scene().get<PrefabInstance>(twin).source == "prefabs/Lamp (2).json");
    CHECK(holds(root / Roots::Folder::prefabs / "Lamp.json", first));
    CHECK(desk.said("Saved prefab 'Lamp (2)'"));
    CHECK(listPrefabs() == std::vector<std::string>{"prefabs/Lamp (2).json", "prefabs/Lamp.json"});

    // A step that names the saved subtrees would undo to values the scene no longer stores, so those steps go.
    CHECK(desk.state.document.commands.undoDepth() == 1);
    undo(desk.ec);
    CHECK(!desk.scene().isAlive(stray));

    Reopened again(desk, root / Roots::Folder::scenes / "lamps.json");
    int bulbs = 0;
    again.scene.forEach<PrefabInstance, Hierarchy>([&](
        EntityId,
        const PrefabInstance&,
        const Hierarchy& node
    ) {
        bulbs += node.firstChild() ? 1 : 0;
    });
    CHECK(bulbs == 2);
}

TEST("Save as Prefab of a changed instance makes a second prefab, and the first and its other instance stay as they were") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId other    = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const std::string first = readText(root / Roots::Folder::prefabs / "Lamp.json");

    turnRed(desk, lamp);
    rename(desk, lamp, "Beacon");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    CHECK(listPrefabs() == std::vector<std::string>{"prefabs/Beacon.json", "prefabs/Lamp.json"});
    CHECK(holds(root / Roots::Folder::prefabs / "Lamp.json", first));
    CHECK(scene.get<PrefabInstance>(other).source == "prefabs/Lamp.json");
    CHECK(scene.get<Light>(other).color != RED);
    CHECK(scene.get<PrefabInstance>(lamp).source == "prefabs/Beacon.json");
    CHECK(scene.get<PrefabInstance>(lamp).overrides.empty());

    const EntityId placed = placePrefab(desk.ec, "prefabs/Beacon.json", glm::vec3(0.0f));
    REQUIRE(placed);
    CHECK(scene.get<Light>(placed).color == RED);
}

TEST("a prefab is placed with the turn and the scale that its root was saved with, where it is put") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    const glm::quat turned = glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 small(0.6f);
    scene.get<Transform>(lamp) = Transform{glm::vec3(1.0f, 2.0f, 3.0f), turned, small};
    REQUIRE(saveAsPrefab(desk.ec, lamp));

    const glm::vec3 at(4.0f, 0.0f, 0.0f);
    const EntityId other = placeLamp(desk, at);
    for (int again = 0; again < 2; ++again) {
        const Transform& stands = scene.get<Transform>(other);
        CHECK(stands.position == at);
        CHECK(glm::angle(glm::inverse(stands.rotation) * turned) < 1e-3f);
        CHECK(stands.scale == small);
        undo(desk.ec);
        redo(desk.ec);
    }
}

TEST("Save as Prefab says which reference it cannot keep, and keeps one inside the prefab without a word") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId post  = makeLamp(desk, "Post");
    const EntityId gate  = createEntity(desk.ec, EntityKind::Cube);
    const EntityId hinge = createEntity(desk.ec, EntityKind::Sphere, gate);
    scene.add(hinge, Joint{}).connected = gate;
    REQUIRE(saveAsPrefab(desk.ec, gate));
    CHECK(desk.said("Saved prefab 'Cube'"));
    CHECK(!desk.said("reference"));

    const EntityId door = createEntity(desk.ec, EntityKind::Sphere);
    scene.add(door, Joint{}).connected = post;
    REQUIRE(saveAsPrefab(desk.ec, door));
    CHECK(desk.said("Saved prefab 'Sphere' without its reference to 'Post'"));
}

TEST("Save as Prefab and an Apply clear in the open instance the reference that the prefab cannot keep, and no other") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId post  = makeLamp(desk, "Post");
    const EntityId gate  = createEntity(desk.ec, EntityKind::Cube);
    const EntityId hinge = createEntity(desk.ec, EntityKind::Sphere, gate);
    scene.add(gate, Joint{}).connected  = post;
    scene.add(hinge, Joint{}).connected = gate;

    REQUIRE(saveAsPrefab(desk.ec, gate));
    CHECK(!scene.get<Joint>(gate).connected);
    CHECK(scene.get<Joint>(hinge).connected == gate);

    // As a Joint that was added to the instance has it.
    scene.get<Joint>(gate).connected = post;
    REQUIRE(applyToPrefab(desk.ec, gate));
    CHECK(!scene.get<Joint>(gate).connected);
    CHECK(scene.get<Joint>(hinge).connected == gate);
}

TEST("Apply to Prefab on an instance's card writes over the instance's own prefab") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    turnRed(desk, lamp);
    desk.state.document.selection.select(lamp);

    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    ImGuiID apply = 0;
    pointer.frame([&] {
        draw();
        ImGui::PushID("Prefab Instance");
        apply = ImGui::GetID("Apply to Prefab");
        ImGui::PopID();
    });
    ImGui::ActivateItemByID(apply);
    pointer.frame(draw);
    CHECK(listPrefabs() == std::vector<std::string>{"prefabs/Lamp.json"});
    CHECK(desk.scene().get<Light>(other).color == RED);
}

TEST("a prefab saves with it the changed materials and terrain that it uses, and the scene's save the rest") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    const std::string saved = R"({"roughness": 0.25})";
    const auto changed = [&](const char* name) {
        writeText(root / name, saved);
        const MaterialHandle material = loadAsset<MaterialAsset>(name, resources);
        REQUIRE(material);
        resources.edit(material).roughness = 0.5f;
        resources.commit(material);
        return material;
    };
    const MaterialHandle glass = changed("assets/glass.material");
    const MaterialHandle grass = changed("assets/grass.material");
    changed("assets/wall.material");
    const TerrainHandle ground = createNewTerrain(resources);
    const TerrainHandle field  = createNewTerrain(resources);
    resources.edit(ground).layers[0] = grass;
    resources.commit(ground);

    const EntityId lamp = makeLamp(desk, "Lamp");
    const EntityId bulb = bulbOf(scene, lamp);
    scene.get<Mesh>(bulb).material = glass;
    scene.add(bulb, Terrain{ground});
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    CHECK(!holds(root / "assets/glass.material", saved));
    CHECK(!holds(root / "assets/grass.material", saved));
    CHECK(std::filesystem::exists(root / resources.get(ground).name()));
    CHECK(holds(root / "assets/wall.material", saved));
    CHECK(!std::filesystem::exists(root / resources.get(field).name()));

    REQUIRE(writeAssets(resources).missed().empty());
    CHECK(!holds(root / "assets/wall.material", saved));
    CHECK(std::filesystem::exists(root / resources.get(field).name()));
}

TEST("an edit inside an instance is its override, Apply writes it to the prefab and Revert All takes it back") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const float authored = desk.scene().get<Light>(lamp).intensity;
    const glm::vec3 origin(0.0f);
    const EntityId other = placePrefab(desk.ec, "prefabs/Lamp.json", origin);
    REQUIRE(other);
    desk.state.document.commands.endGesture();

    setIntensity(desk, lamp, authored + 5.0f);
    const auto overrides = [&] { return desk.scene().get<PrefabInstance>(lamp).overrides; };
    REQUIRE(overrides().size() == 1);
    CHECK(overrides()[0].component == "Light");
    CHECK(overrides()[0].field == "intensity");
    undo(desk.ec);
    CHECK(overrides().empty());
    CHECK(desk.scene().get<Light>(lamp).intensity == authored);
    redo(desk.ec);
    CHECK(overrides().size() == 1);

    PrefabOverrides::revertAll(desk.ec, lamp);
    CHECK(overrides().empty());
    CHECK(desk.scene().get<Light>(lamp).intensity == authored);
    undo(desk.ec);
    CHECK(desk.scene().get<Light>(lamp).intensity == authored + 5.0f);

    REQUIRE(applyToPrefab(desk.ec, lamp));
    CHECK(overrides().empty());
    CHECK(desk.scene().get<Light>(other).intensity == authored + 5.0f);
    rename(desk, other, "Other");
    Reopened again(desk, root / Roots::Folder::scenes / "lamps.json");
    CHECK(again.intensityOf("Lamp") == authored + 5.0f);
    CHECK(again.intensityOf("Other") == authored + 5.0f);
}

TEST("an edit of a field that the prefab's older file lacks holds over undo and redo, and in the scene opened again") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const std::filesystem::path prefab = root / Roots::Folder::prefabs / "Lamp.json";
    nlohmann::json older = parseJson(readText(prefab));
    older["entities"][0]["components"]["Light"].erase("intensity");
    writeText(prefab, older.dump());

    setIntensity(desk, lamp, 42.0f);
    undo(desk.ec);
    redo(desk.ec);
    CHECK(desk.scene().get<Light>(lamp).intensity == 42.0f);
    Reopened again(desk, root / Roots::Folder::scenes / "lamps.json");
    CHECK(again.intensityOf("Lamp") == 42.0f);
}

TEST("Apply builds the other instances again where they stand, each with its overrides, and a part of one keeps the id a Joint holds") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId yard  = createEntity(desk.ec, EntityKind::Empty);
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const EntityId last  = createEntity(desk.ec, EntityKind::Empty);
    for (const EntityId child : {other, last}) HierarchyOperations::setParent(scene, child, yard);
    setIntensity(desk, other, 42.0f);
    const EntityId bulb  = bulbOf(scene, other);
    const EntityId frame = createEntity(desk.ec, EntityKind::Cube);
    Joint joint;
    joint.connected = bulb;
    addComponent(desk.ec, {frame}, joint, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();

    turnRed(desk, lamp);
    const EntityId shade = giveShade(scene, lamp);
    REQUIRE(applyToPrefab(desk.ec, lamp));
    CHECK(scene.get<Light>(other).color == RED);
    CHECK(scene.get<Light>(other).intensity == 42.0f);
    CHECK(scene.get<PrefabInstance>(other).overrides.size() == 1);
    CHECK(scene.get<Transform>(other).position == glm::vec3(4.0f, 0.0f, 0.0f));
    CHECK(HierarchyOperations::parentOf(scene, other) == yard);
    CHECK(scene.get<Hierarchy>(other).nextSibling() == last);
    CHECK(scene.get<Joint>(frame).connected == bulb);
    CHECK(bulbOf(scene, other) == bulb);
    CHECK(partOf(scene, other, scene.get<PrefabEntity>(shade).uid));

    // The next Apply, from the other one, keeps what the first wrote.
    REQUIRE(applyToPrefab(desk.ec, other));
    CHECK(scene.get<Light>(lamp).color == RED);
    CHECK(scene.get<Light>(lamp).intensity == 42.0f);
    CHECK(scene.isAlive(shade));
}

TEST("an instance that undo or redo brings back after an Apply is built as the file is then, and what named a part of it still does") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const auto step = [&](EditorCommand command) { REQUIRE(runCommand(desk.ec, command)); };
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId shade  = giveShade(scene, lamp);
    const EntityId frame  = createEntity(desk.ec, EntityKind::Cube);
    addComponent(desk.ec, {frame}, Joint{}, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();
    const EntityId placed = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const EntityId gone   = placeLamp(desk, {8.0f, 0.0f, 0.0f});
    const EntityId crate  = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    for (const EntityId id : {gone, crate}) {
        deleteEntity(scene, desk.state, id);
        desk.state.document.commands.endGesture();
    }

    turnRed(desk, lamp);
    REQUIRE(applyToPrefab(desk.ec, lamp));
    const uint32_t uid = scene.get<PrefabEntity>(shade).uid;

    // The part that is new in the file took no slot that a step waits for.
    step(EditorCommand::Undo);
    CHECK(scene.isAlive(crate));
    step(EditorCommand::Undo);
    REQUIRE(scene.isAlive(gone));
    CHECK(scene.get<Light>(gone).color == RED);
    CHECK(partOf(scene, gone, uid));
    CHECK(!desk.said("skipped"));

    for (int back = 0; back < 2; ++back) step(EditorCommand::Undo);
    REQUIRE(!scene.isAlive(gone));
    const EntityId held = partOf(scene, placed, uid);
    REQUIRE(held);
    {
        EditScope<Joint> joint(desk.ec, frame, "Edit Joint");
        joint->connected = held;
    }
    desk.state.document.commands.endGesture();
    for (int back = 0; back < 2; ++back) step(EditorCommand::Undo);
    REQUIRE(!scene.isAlive(placed));
    for (int again = 0; again < 2; ++again) step(EditorCommand::Redo);
    CHECK(scene.get<Light>(placed).color == RED);
    CHECK(scene.get<Joint>(frame).connected == held);
    CHECK(partOf(scene, placed, uid) == held);
}

TEST("undo brings back what was deleted before an entity was made, though Save as Prefab or an Apply dropped the step that made it") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId sign = makeLamp(desk, "Sign");

    deleteEntity(scene, desk.state, sign);
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    undo(desk.ec);
    CHECK(scene.isAlive(sign));
    CHECK(scene.isAlive(lamp));

    deleteEntity(scene, desk.state, sign);
    const EntityId placed = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    turnRed(desk, placed);
    REQUIRE(applyToPrefab(desk.ec, placed));
    undo(desk.ec);
    CHECK(scene.isAlive(sign));
    CHECK(scene.isAlive(placed));
}

TEST("an instance that undo brings back stands as it was while its prefab cannot be built") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    setIntensity(desk, lamp, 42.0f);
    deleteEntity(scene, desk.state, lamp);
    desk.state.document.commands.endGesture();

    const std::filesystem::path file = root / Roots::Folder::prefabs / "Lamp.json";
    writeText(file, misread(readText(file)));
    REQUIRE(runCommand(desk.ec, EditorCommand::Undo));
    REQUIRE(scene.isAlive(lamp));
    REQUIRE(scene.has<Light>(lamp));
    CHECK(scene.get<Light>(lamp).intensity == 42.0f);
    CHECK(bulbOf(scene, lamp));
}

TEST("the parts deleted from an instance and put back by an Apply are not brought back a second time by undo") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    giveShade(scene, bulbOf(scene, lamp));
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const EntityId bulb  = bulbOf(scene, other);
    const EntityId shade = scene.get<Hierarchy>(bulb).firstChild();
    REQUIRE(shade);
    for (const EntityId part : {shade, bulb}) {
        deleteEntity(scene, desk.state, part);
        desk.state.document.commands.endGesture();
    }
    REQUIRE(!bulbOf(scene, other));

    turnRed(desk, lamp);
    REQUIRE(applyToPrefab(desk.ec, lamp));
    REQUIRE(bulbOf(scene, other));
    const size_t whole = scene.entityCount();
    for (int back = 0; back < 2; ++back) {
        REQUIRE(runCommand(desk.ec, EditorCommand::Undo));
        CHECK(scene.entityCount() == whole);
    }
    CHECK(desk.said("its prefab has put it back"));
}

TEST("what undo or redo brings back into an instance is a part of it only while the prefab has it, and else the editor says how to keep it") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    const auto step   = [&](EditorCommand command) { REQUIRE(runCommand(desk.ec, command)); };
    const auto remove = [&](EntityId id) {
        deleteEntity(scene, desk.state, id);
        desk.state.document.commands.endGesture();
    };
    const EntityId lamp = makeLamp(desk, "Lamp");
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube, lamp);
    desk.state.document.commands.endGesture();
    step(EditorCommand::Undo);
    REQUIRE(saveAsPrefab(desk.ec, lamp));

    const EntityId bulb = bulbOf(scene, lamp);
    REQUIRE(bulb);
    step(EditorCommand::Redo);
    REQUIRE(scene.isAlive(cube));
    CHECK(desk.said("'Cube' is not in the prefab"));
    REQUIRE(applyToPrefab(desk.ec, lamp));
    CHECK(scene.has<PrefabEntity>(cube));

    remove(bulb);
    step(EditorCommand::Undo);
    CHECK(scene.has<PrefabEntity>(bulb));
    CHECK(!desk.said("'Sphere'"));
    remove(bulb);
    REQUIRE(applyToPrefab(desk.ec, lamp));
    step(EditorCommand::Undo);
    REQUIRE(scene.isAlive(bulb));
    CHECK(!scene.has<PrefabEntity>(bulb));
    CHECK(desk.said("'Sphere' is not in the prefab"));
    REQUIRE(applyToPrefab(desk.ec, lamp));
    Reopened again(desk, root / Roots::Folder::scenes / "lamps.json");
    CHECK(again.scene.entityCount() == 3);

    // An instance is no part of another, so an Apply could not keep it there.
    const EntityId yard = createEntity(desk.ec, EntityKind::Empty);
    desk.state.document.commands.endGesture();
    const EntityId post = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    HierarchyOperations::setParent(scene, post, yard);
    remove(post);
    REQUIRE(saveAsPrefab(desk.ec, yard));
    step(EditorCommand::Undo);
    REQUIRE(scene.isAlive(post));
    CHECK(!Prefab::isUnbuiltInstance(scene, post));
    CHECK(desk.said("move it out of the instance"));
}

TEST("a part that was deleted before its instance was saved as another prefab comes back by undo, though another part has its number there") {
    for (const bool unpacked : {true, false}) {
        Bench bench;
        Desk& desk = bench.desk;
        openProject();
        Scene& scene = desk.scene();
        const auto remove = [&](EntityId id) {
            deleteEntity(scene, desk.state, id);
            desk.state.document.commands.endGesture();
        };
        const EntityId lamp = makeLamp(desk, "Lamp");
        const EntityId bulb = bulbOf(scene, lamp);
        const EntityId cap  = createEntity(desk.ec, EntityKind::Cube, lamp);
        desk.state.document.commands.endGesture();
        REQUIRE(saveAsPrefab(desk.ec, lamp));
        const uint32_t uid = scene.get<PrefabEntity>(bulb).uid;

        remove(bulb);
        if (unpacked) {
            unpackPrefab(desk.ec, lamp);
            REQUIRE(saveAsPrefab(desk.ec, lamp));
        } else {
            remove(cap);
            REQUIRE(saveAsPrefab(desk.ec, lamp));
            REQUIRE(runCommand(desk.ec, EditorCommand::Undo));
            REQUIRE(applyToPrefab(desk.ec, lamp));
        }
        REQUIRE(scene.get<PrefabEntity>(cap).uid == uid);

        REQUIRE(runCommand(desk.ec, EditorCommand::Undo));
        REQUIRE(scene.isAlive(bulb));
        CHECK(!scene.has<PrefabEntity>(bulb));
        CHECK(desk.said("'Sphere' is not in the prefab"));
        REQUIRE(applyToPrefab(desk.ec, lamp));
        CHECK(scene.get<PrefabEntity>(bulb).uid != uid);
        CHECK(scene.get<PrefabEntity>(cap).uid == uid);
    }
}

TEST("Apply over a prefab that another program changed is refused once, says what writes over it, and then writes") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    turnRed(desk, lamp);
    REQUIRE(applyToPrefab(desk.ec, lamp));

    const std::filesystem::path file = root / Roots::Folder::prefabs / "Lamp.json";
    const std::string outside = readText(file) + "\n";
    writeText(file, outside);
    CHECK(!applyToPrefab(desk.ec, lamp));
    CHECK(desk.said("Lamp.json changed outside the editor since it was read: use Apply to Prefab again to write over it"));
    CHECK(holds(file, outside));
    CHECK(applyToPrefab(desk.ec, lamp));
    CHECK(!holds(file, outside));

    // The other program writes the same again, over what the Apply wrote.
    writeText(file, outside);
    CHECK(!applyToPrefab(desk.ec, lamp));
}

TEST("an Apply drops the steps that would put a behavior or a component of the last build back in another instance, and keeps the rest") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(scene, lamp);
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const size_t placed  = desk.state.document.commands.undoDepth();
    EditorActions::addBehavior(desk.ec, {other}, "Lamplighter");
    desk.state.document.commands.endGesture();
    for (const EntityId id : {other, lamp}) {
        addComponent(desk.ec, {id}, Rigidbody{}, "Rigidbody", "Add Rigidbody");
        desk.state.document.commands.endGesture();
    }
    {
        EditScope<Rigidbody> body(desk.ec, other, "Edit Rigidbody");
        body->mass = 7.0f;
    }
    desk.state.document.commands.endGesture();
    setIntensity(desk, other, 42.0f);
    REQUIRE(desk.state.document.commands.undoDepth() == placed + 5);

    turnRed(desk, lamp);
    REQUIRE(applyToPrefab(desk.ec, lamp));
    REQUIRE(scene.get<ScriptComponent>(other).behaviors.size() == 1);
    REQUIRE(scene.has<Rigidbody>(other));
    CHECK(scene.get<Rigidbody>(other).mass == scene.get<Rigidbody>(lamp).mass);
    CHECK(desk.state.document.commands.undoDepth() == placed + 2);
    REQUIRE(runCommand(desk.ec, EditorCommand::Undo));
    CHECK(scene.get<Light>(other).intensity == scene.get<Light>(lamp).intensity);
    CHECK(scene.get<Light>(other).color == RED);
}

TEST("a prefab renamed is named so by the scene's file, its open instance and the behavior that places it, and undo takes it back") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const std::string was = "prefabs/Lamp.json";
    const std::string now = "prefabs/street/Post.json";
    PrefabRef& placed = Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(scene, scene.createEntity()).lamp;
    placed.path = was;
    const std::filesystem::path saved = root / Roots::Folder::scenes / "lamps.json";
    REQUIRE(SceneSerializer::save(scene, desk.resources(), saved.string()));

    const auto isNamed = [&](const std::string& name, const std::string& other) {
        CHECK(listPrefabs() == std::vector<std::string>{name});
        CHECK(readText(saved).find("\"" + name + "\"") != std::string::npos);
        CHECK(readText(saved).find("\"" + other + "\"") == std::string::npos);
        CHECK(scene.get<PrefabInstance>(lamp).source == name);
        CHECK(placed.path == name);
    };
    REQUIRE(renamePrefab(desk.ec, was, "prefabs/street/Post"));
    isNamed(now, was);
    REQUIRE(runCommand(desk.ec, EditorCommand::Undo));
    isNamed(was, now);
}

TEST("a rename reaches what is held as text: an override's value, a behavior without its type, and what Copy took") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    desk.state.document.selection.select(lamp);
    copySelection(desk.ec);
    PrefabInstance& instance = scene.get<PrefabInstance>(lamp);
    instance.overrides.push_back({PrefabEntity::ROOT, "Script", "lamp", R"("prefabs/Lamp.json")"});
    ScriptComponent& script = scene.add(scene.createEntity(), ScriptComponent{});
    script.unknown.push_back({"Gone", R"({"lamp":"prefabs/Lamp.json"})"});
    desk.state.document.componentClipboard = std::string("a card's Copy");

    REQUIRE(renamePrefab(desk.ec, "prefabs/Lamp.json", "Post"));
    CHECK(instance.overrides.back().value == R"("prefabs/Post.json")");
    CHECK(script.unknown.back().properties == R"({"lamp":"prefabs/Post.json"})");
    CHECK(desk.state.shell.entityClipboard->entities.find(R"("prefabs/Post.json")") != std::string::npos);
    CHECK(!desk.state.document.componentClipboard.has_value());
}

TEST("a rename that writes a prefab's file is the editor's own change, and the next Apply is not refused for it") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    REQUIRE(saveAsPrefab(desk.ec, makeLamp(desk, "Glow")));
    const EntityId lamp = makeLamp(desk, "Lamp");
    Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(desk.scene(), lamp).lamp.path = "prefabs/Glow.json";
    REQUIRE(saveAsPrefab(desk.ec, lamp));

    REQUIRE(renamePrefab(desk.ec, "prefabs/Glow.json", "Ember"));
    const std::string written = readText(root / Roots::Folder::prefabs / "Lamp.json");
    REQUIRE(written.find("\"prefabs/Ember.json\"") != std::string::npos);
    CHECK(applyToPrefab(desk.ec, lamp));
}

TEST("a prefab is deleted only while neither the scene nor a behavior names it, and the history goes with it") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    const std::string path = "prefabs/Lamp.json";
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));

    CHECK(!deletePrefab(desk.ec, path));
    CHECK(desk.said("The open scene uses " + path));
    deleteEntity(scene, desk.state, lamp);
    desk.state.document.commands.endGesture();
    PrefabRef& placed = Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(scene, scene.createEntity()).lamp;
    placed.path = path;
    CHECK(!deletePrefab(desk.ec, path));
    REQUIRE(std::filesystem::exists(root / path));

    placed.path.clear();
    CHECK(deletePrefab(desk.ec, path));
    CHECK(!std::filesystem::exists(root / path));
    CHECK(desk.state.document.commands.undoDepth() == 0);
}

TEST("a prefab stays under prefabs/, and is neither renamed nor deleted while the game plays") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const std::string path = "prefabs/Lamp.json";
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    deleteEntity(desk.scene(), desk.state, lamp);
    desk.state.document.commands.endGesture();

    CHECK(!renamePrefab(desk.ec, path, "assets/Lamp.json"));
    CHECK(desk.said("A prefab stays in prefabs"));
    desk.startPlay();
    CHECK(!renamePrefab(desk.ec, path, "Post"));
    CHECK(!deletePrefab(desk.ec, path));
    CHECK(std::filesystem::exists(root / path));
    desk.stop();
}

TEST("Apply writes nothing over a prefab that did not open or did not build, and the overrides stay") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    setIntensity(desk, lamp, 5.0f);
    const std::filesystem::path scene = root / Roots::Folder::scenes / "lamps.json";
    REQUIRE(SceneSerializer::save(desk.scene(), desk.resources(), scene.string()));

    const std::filesystem::path prefab = root / Roots::Folder::prefabs / "Lamp.json";
    const std::string whole = readText(prefab);
    for (const std::string& broken : {whole.substr(0, whole.size() / 2), misread(whole)}) {
        writeText(prefab, broken);
        desk.open(scene.string());
        EntityId left;
        desk.scene().forEach<PrefabInstance>([&](EntityId id, const PrefabInstance&) { left = id; });
        REQUIRE(left);
        CHECK(!applyToPrefab(desk.ec, left));
        CHECK(!saveAsPrefab(desk.ec, left));
        CHECK(!Prefab::save(desk.scene(), left, "prefabs/Lamp.json", desk.resources()));
        CHECK(holds(prefab, broken));
        CHECK(desk.scene().get<PrefabInstance>(left).overrides.size() == 1);
    }
}

TEST("inside an instance, what the scene could not store is refused and what it could is kept") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId bulb     = scene.get<Hierarchy>(lamp).firstChild();
    const EntityId outsider = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    const std::string before = desk.sceneText();
    const size_t depth = desk.state.document.commands.undoDepth();

    CHECK(!createEntity(desk.ec, EntityKind::Cube, bulb));
    CHECK(desk.said("prefab"));
    reparent(desk.ec, {outsider}, {bulb}, "Reparent");
    reparent(desk.ec, {bulb}, {}, "Reparent");
    desk.state.document.selection.select(bulb);
    groupSelection(scene, desk.state);
    CHECK(!saveAsPrefab(desk.ec, bulb));
    CHECK(desk.said("select 'Lamp', the instance root"));
    CHECK(changes(before, desk.sceneText()) == "");
    CHECK(desk.state.document.commands.undoDepth() == depth);

    // Adding a component to an entity inside works, and the toast says it is not stored in the scene.
    reparent(desk.ec, {lamp}, {outsider}, "Reparent");
    CHECK(scene.get<Hierarchy>(lamp).parent() == outsider);
    addComponent(desk.ec, {bulb}, Rigidbody{}, "Rigidbody", "Add Rigidbody");
    CHECK(scene.has<Rigidbody>(bulb));
    CHECK(desk.said("not stored in the scene"));
}

TEST("a duplicated instance is built from its prefab again with its overrides, and a deleted one comes back whole") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    setIntensity(desk, lamp, 42.0f);
    // The prefab file changes after the instance was built.
    const EntityId red = makeLamp(desk, "Red");
    {
        EditScope<Light> light(desk.ec, red, "Edit Light");
        light->color = {1.0f, 0.0f, 0.0f};
    }
    REQUIRE(Prefab::save(scene, red, "prefabs/Lamp.json", desk.resources()));

    desk.state.document.selection.select(lamp);
    duplicateSelection(desk.ec);
    desk.state.document.commands.endGesture();
    const EntityId copy = desk.state.document.selection.active();
    REQUIRE(copy);
    REQUIRE(copy != lamp);
    REQUIRE(scene.has<PrefabInstance>(copy));
    CHECK(scene.get<PrefabInstance>(copy).source == "prefabs/Lamp.json");
    CHECK(scene.get<PrefabInstance>(copy).overrides.size() == 1);
    CHECK(scene.get<Light>(copy).intensity == 42.0f);
    CHECK(scene.get<Light>(copy).color == glm::vec3(1.0f, 0.0f, 0.0f));
    CHECK(scene.get<Hierarchy>(copy).firstChild());

    // A copy of one part of an instance goes to the root, at the same place in the world.
    const EntityId bulb = scene.get<Hierarchy>(lamp).firstChild();
    desk.state.document.selection.select(bulb);
    duplicateSelection(desk.ec);
    desk.state.document.commands.endGesture();
    const EntityId loose = desk.state.document.selection.active();
    REQUIRE(loose != bulb);
    const Hierarchy* link = scene.tryGet<Hierarchy>(loose);
    CHECK(!(link && link->parent()));
    CHECK(!scene.has<PrefabEntity>(loose));
    undo(desk.ec);

    const std::string whole = desk.sceneText();
    deleteEntity(scene, desk.state, copy);
    desk.state.document.commands.endGesture();
    undo(desk.ec);
    CHECK(changes(whole, desk.sceneText()) == "");
}

TEST("Unpack keeps the entities, and the scene stores them instead of the prefab") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    setIntensity(desk, lamp, 42.0f);

    unpackPrefab(desk.ec, lamp);
    CHECK(!desk.scene().has<PrefabInstance>(lamp));
    CHECK(desk.scene().get<Light>(lamp).intensity == 42.0f);

    std::filesystem::remove(root / Roots::Folder::prefabs / "Lamp.json");
    Reopened again(desk, root / Roots::Folder::scenes / "lamps.json");
    CHECK(again.intensityOf("Lamp") == 42.0f);
    int parts = 0;
    again.scene.forEachEntity([&](EntityId) { ++parts; });
    CHECK(parts == 2);

    undo(desk.ec);
    CHECK(desk.scene().has<PrefabInstance>(lamp));
}

TEST("a joint into an instance holds what it held over Unpack, its undo and its redo") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId bulb  = scene.get<Hierarchy>(lamp).firstChild();
    const EntityId frame = createEntity(desk.ec, EntityKind::Cube);
    Joint joint;
    joint.connected = bulb;
    addComponent(desk.ec, {frame}, joint, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();

    unpackPrefab(desk.ec, lamp);
    desk.state.document.commands.endGesture();
    const auto holdsBulb = [&] {
        const EntityId held = scene.get<Joint>(frame).connected;
        return scene.isAlive(held) && held.slot() == bulb.slot();
    };
    for (int time = 0; time < 2; ++time) {
        undo(desk.ec);
        CHECK(holdsBulb());
        redo(desk.ec);
        CHECK(holdsBulb());
    }
}

TEST("a Joint set to an entity of an instance just placed, both undone and both redone, holds it again") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    REQUIRE(saveAsPrefab(desk.ec, makeLamp(desk, "Lamp")));
    // One cube's joint names the instance's root, and the other's an entity inside it.
    const EntityId frames[2] = {
        createEntity(desk.ec, EntityKind::Cube),
        createEntity(desk.ec, EntityKind::Cube),
    };
    for (const EntityId frame : frames) addComponent(desk.ec, {frame}, Joint{}, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();
    const glm::vec3 origin(0.0f);
    const EntityId placed = placePrefab(desk.ec, "prefabs/Lamp.json", origin);
    REQUIRE(placed);
    desk.state.document.commands.endGesture();
    const EntityId held[2] = {placed, scene.get<Hierarchy>(placed).firstChild()};
    for (int i = 0; i < 2; ++i) {
        {
            EditScope<Joint> joint(desk.ec, frames[i], "Edit Joint");
            joint->connected = held[i];
        }
        desk.state.document.commands.endGesture();
    }

    for (int step = 0; step < 3; ++step) undo(desk.ec);
    REQUIRE(!scene.isAlive(placed));
    for (int step = 0; step < 3; ++step) redo(desk.ec);
    CHECK(scene.get<Joint>(frames[0]).connected == placed);
    CHECK(scene.get<Joint>(frames[1]).connected == held[1]);
    CHECK(scene.isAlive(held[1]));
}

TEST("Stop keeps the history and every id when a prefab changed on disk in play") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    setIntensity(desk, lamp, 4.0f);
    const size_t depth = desk.state.document.commands.undoDepth();
    const std::vector<EntityId> atPlay = entityIds(scene);

    // As if another program saved the prefab file while the game runs.
    desk.startPlay();
    const std::filesystem::path file = root / Roots::Folder::prefabs / "Lamp.json";
    nlohmann::json doc    = parseJson(readText(file));
    nlohmann::json gained = doc["entities"].back();
    gained["uid"]  = doc["nextUid"];
    doc["nextUid"] = doc["nextUid"].get<int>() + 1;
    doc["entities"].push_back(gained);
    writeText(file, doc.dump());
    desk.stop();

    CHECK(entityIds(scene) == atPlay);
    CHECK(desk.state.document.commands.undoDepth() == depth);
    CHECK(!desk.said("Undo history cleared"));
    undo(desk.ec);
    CHECK(scene.get<Light>(lamp).intensity != 4.0f);
}

TEST("Revert on a component the prefab no longer defines is refused, and the override kept") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    setIntensity(desk, lamp, 42.0f);

    // Under the same name, from a subtree with no light.
    const EntityId bare = createEntity(desk.ec, EntityKind::Empty);
    REQUIRE(Prefab::save(scene, bare, "prefabs/Lamp.json", desk.resources()));
    desk.state.document.commands.endGesture();
    const size_t depth = desk.state.document.commands.undoDepth();

    PrefabOverrides::revertComponent(desk.ec, lamp, "Light");
    PrefabOverrides::revertAll(desk.ec, lamp);
    CHECK(scene.get<PrefabInstance>(lamp).overrides.size() == 1);
    CHECK(scene.get<Light>(lamp).intensity == 42.0f);
    CHECK(desk.said("no longer defines"));
    CHECK(desk.state.document.commands.undoDepth() == depth);
}

TEST("an override undone once its entity is gone says so, and not that the prefab lost the component") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    setIntensity(desk, lamp, 42.0f);

    // Gone without the history, as when a rebuilt instance does not have the entity any more.
    scene.destroyEntity(lamp);
    undo(desk.ec);
    CHECK(desk.said("this edit was on is gone"));
    CHECK(!desk.said("no longer defines"));
}

TEST("a copy of a part of an instance lands outside it, and nothing takes a new child inside one") {
    Scene scene;
    const EntityId house = scene.createEntity();
    const EntityId door  = scene.createEntity();
    const EntityId knob  = scene.createEntity();
    const EntityId shelf = scene.createEntity();
    scene.add(house, PrefabInstance{});
    HierarchyOperations::setParent(scene, door, house);
    HierarchyOperations::setParent(scene, knob, door);

    // A copy of the knob asks for the knob's parent, as Duplicate does, and Paste in the same world.
    CHECK(!copyParent(scene, door));
    CHECK(!copyParent(scene, house));
    CHECK(copyParent(scene, shelf) == shelf);
    CHECK(refusesNewChild(scene, knob));
    CHECK(refusesNewChild(scene, house));
    CHECK(!refusesNewChild(scene, shelf));
    CHECK(!refusesNewChild(scene, EntityId{}));
    scene.destroyEntity(shelf);
    CHECK(!copyParent(scene, shelf));
    CHECK(!copyParent(scene, EntityId{}));
}

// The prefab workflow: Save as Prefab, Apply, Revert All, Unpack, and the file renamed and deleted.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "actions/asset_actions.h"
#include "actions/clipboard_actions.h"
#include "actions/component_actions.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "actions/prefab_actions.h"
#include "base/math/axes.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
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
#include "system/physics/authoring/ragdoll_build.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"
#include "undo/component_edit.h"
#include "undo/prefab_overrides.h"
#include "view/view_placement.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/rig.h"
#include "harness/scratch.h"

namespace EditorPrefabs {

class Lamplighter : public Vkm::Engine::Behavior<Lamplighter> {
    public:
        Vkm::Engine::PrefabRef lamp;
        Vkm::Engine::EntityId  waitsAt;
        float                  seconds = 1.0f;
};

} // namespace EditorPrefabs

VKM_BEHAVIOR(::EditorPrefabs::Lamplighter)
    VKM_F(lamp, "The lamp it puts up")
    VKM_F(waitsAt)
    VKM_F(seconds)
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
    const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight, {});
    rename(desk, lamp, name);
    createEntity(desk.ec, EntityKind::Sphere, {}, lamp);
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

// A view that looks straight down at a place on the ground puts it there, or on what stands there.
EntityId placeAt(Desk& desk, const std::string& path, const glm::vec3& at) {
    const float above = 10.0f;
    return placePrefab(desk.ec, path, ViewAim{{at + Math::WORLD_UP * above, -Math::WORLD_UP}, {}, above, true});
}

EntityId placeLamp(Desk& desk, const glm::vec3& at) {
    const EntityId placed = placeAt(desk, "prefabs/Lamp.json", at);
    REQUIRE(placed);
    desk.state.document.commands.endGesture();
    return placed;
}

// As another program does.
void setInFile(const std::filesystem::path& prefab, const char* field, const nlohmann::json& value) {
    nlohmann::json doc = nlohmann::json::parse(readText(prefab));
    doc["entities"][0]["components"]["Light"][field] = value;
    writeText(prefab, doc.dump());
}

EntityId bulbOf(const Scene& scene, EntityId lamp) {
    const Hierarchy* node = scene.tryGet<Hierarchy>(lamp);
    return node ? node->firstChild() : EntityId{};
}

EntityId addTo(Desk& desk, EntityId parent) {
    const EntityId added = createEntity(desk.ec, EntityKind::Empty, {}, parent);
    desk.state.document.commands.endGesture();
    return added;
}

EditorPrefabs::Lamplighter& lamplighterOf(Scene& scene, EntityId lamp) {
    return static_cast<EditorPrefabs::Lamplighter&>(*scene.get<ScriptComponent>(lamp).behaviors.front());
}

template <typename Change>
void changeLamplighter(Desk& desk, EntityId lamp, Change&& change) {
    {
        EditScope<ScriptComponent> script(desk.ec, lamp, "Edit Behavior");
        change(lamplighterOf(desk.scene(), lamp));
    }
    desk.state.document.commands.endGesture();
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

TEST("Save as Prefab writes a subtree to a file of its own, which undo deletes unless the saved scene names it, and what is placed from it is as it was saved") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    const auto sourceOf = [&](EntityId id) { return scene.get<PrefabInstance>(id).source; };
    const EntityId lamp    = makeLamp(desk, "Lamp");
    const EntityId twin    = makeLamp(desk, "Lamp");
    const glm::quat turned = glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 small(0.6f);
    scene.get<Transform>(lamp) = Transform{glm::vec3(1.0f, 2.0f, 3.0f), turned, small};

    REQUIRE(saveAsPrefab(desk.ec, lamp));
    REQUIRE(scene.has<PrefabInstance>(lamp));
    CHECK(sourceOf(lamp) == "prefabs/Lamp.json");
    const std::string first = readText(root / Roots::Folder::prefabs / "Lamp.json");
    desk.state.document.commands.endGesture();
    REQUIRE(saveAsPrefab(desk.ec, twin));
    CHECK(sourceOf(twin) == "prefabs/Lamp (2).json");
    CHECK(desk.said("Saved prefab 'Lamp (2)'"));

    undo(desk.ec);
    REQUIRE(scene.isAlive(twin));
    CHECK(!scene.has<PrefabInstance>(twin));
    CHECK(listPrefabs() == std::vector<std::string>{"prefabs/Lamp.json"});
    redo(desk.ec);
    CHECK(sourceOf(twin) == "prefabs/Lamp (2).json");
    CHECK(listPrefabs().size() == 2);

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

    turnRed(desk, lamp);
    rename(desk, lamp, "Beacon");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    CHECK(sourceOf(lamp) == "prefabs/Beacon.json");
    CHECK(scene.get<PrefabInstance>(lamp).overrides.empty());
    CHECK(listPrefabs() == std::vector<std::string>{"prefabs/Beacon.json", "prefabs/Lamp (2).json", "prefabs/Lamp.json"});
    CHECK(holds(root / Roots::Folder::prefabs / "Lamp.json", first));
    CHECK(sourceOf(other) == "prefabs/Lamp.json");
    CHECK(scene.get<Light>(other).color != RED);
    const EntityId beacon = placeAt(desk, "prefabs/Beacon.json", at);
    REQUIRE(beacon);
    CHECK(scene.get<Light>(beacon).color == RED);

    Reopened again(desk, root / Roots::Folder::scenes / "lamps.json");
    int bulbs = 0;
    again.scene.forEach<PrefabInstance, Hierarchy>([&](
        EntityId,
        const PrefabInstance&,
        const Hierarchy& node
    ) {
        bulbs += node.firstChild() ? 1 : 0;
    });
    CHECK(bulbs == 4);

    // The scene's file names the Beacon by now.
    for (int back = 0; back < 2; ++back) undo(desk.ec);
    CHECK(sourceOf(lamp) == "prefabs/Lamp.json");
    CHECK(std::filesystem::exists(root / Roots::Folder::prefabs / "Beacon.json"));
    CHECK(desk.said("names prefabs/Beacon.json: the file stays as it is"));
}

TEST("a prefab keeps what its entities name inside it, and what one names outside stays that instance's own") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId post  = makeLamp(desk, "Post");
    const EntityId gate  = createEntity(desk.ec, EntityKind::Cube, {});
    const EntityId hinge = createEntity(desk.ec, EntityKind::Sphere, {}, gate);
    scene.add(hinge, Joint{}).connected = gate;
    scene.add(gate, Joint{}).connected = post;
    const auto heldBy = [&](EntityId entity) { return scene.get<Joint>(entity).connected; };
    REQUIRE(saveAsPrefab(desk.ec, gate));
    CHECK(heldBy(hinge) == gate);
    CHECK(heldBy(gate) == post);

    const EntityId other = placeAt(desk, "prefabs/Cube.json", {4.0f, 0.0f, 0.0f});
    REQUIRE(other);
    desk.state.document.commands.endGesture();
    const EntityId second = bulbOf(scene, other);
    CHECK(heldBy(second) == other);
    CHECK(!heldBy(other));

    // The hinge of this one goes on the post, and the prefab's stays on the gate.
    {
        EditScope<Joint> joint(desk.ec, second, "Edit Joint");
        joint->connected = post;
    }
    desk.state.document.commands.endGesture();
    REQUIRE(applyToPrefab(desk.ec, other));
    const EntityId third = placeAt(desk, "prefabs/Cube.json", {8.0f, 0.0f, 0.0f});
    REQUIRE(third);
    for (int time = 0; time < 2; ++time) {
        CHECK(heldBy(second) == post);
        CHECK(heldBy(hinge) == gate);
        CHECK(heldBy(gate) == post);
        CHECK(heldBy(bulbOf(scene, third)) == third);
        for (int back = 0; back < 2; ++back) undo(desk.ec);
        for (int again = 0; again < 2; ++again) redo(desk.ec);
    }
}

TEST("a prefab whose root draws a mesh stands on the surface that it is placed at, as its root is turned and scaled") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube, {});
    REQUIRE(crate);
    scene.get<Transform>(crate).scale    = {1.0f, 2.0f, 4.0f};
    scene.get<Transform>(crate).rotation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(1.0f, 0.0f, 0.0f));
    REQUIRE(saveAsPrefab(desk.ec, crate));

    const EntityId placed = placeAt(desk, "prefabs/Cube.json", {8.0f, 0.0f, 0.0f});
    REQUIRE(placed);
    CHECK_NEAR(scene.get<Transform>(placed).position.y, 2.0f, 1e-4f);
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
    const EntityId other = placeAt(desk, "prefabs/Lamp.json", origin);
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

    // As a prefab saved before the field was made.
    const std::filesystem::path prefab = root / Roots::Folder::prefabs / "Lamp.json";
    nlohmann::json older = parseJson(readText(prefab));
    older["entities"][0]["components"]["Light"].erase("intensity");
    writeText(prefab, older.dump());
    setIntensity(desk, lamp, 42.0f);
    undo(desk.ec);
    redo(desk.ec);
    CHECK(desk.scene().get<Light>(lamp).intensity == 42.0f);
    Reopened old(desk, root / Roots::Folder::scenes / "lamps.json");
    CHECK(old.intensityOf("Lamp") == 42.0f);
}

TEST("Revert All takes out an override of a part that the prefab no longer has, and undo brings it back") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    rename(desk, bulbOf(scene, other), "Mine");
    deleteEntity(scene, desk.state, bulbOf(scene, lamp));
    REQUIRE(applyToPrefab(desk.ec, lamp));
    REQUIRE(!bulbOf(scene, other));
    const auto overrides = [&] { return scene.get<PrefabInstance>(other).overrides.size(); };
    REQUIRE(overrides() == 1);

    PrefabOverrides::revertAll(desk.ec, other);
    CHECK(overrides() == 0);
    undo(desk.ec);
    CHECK(overrides() == 1);
}

TEST("a behavior in an instance has values and a link of its own, which undo and Revert take back and an Apply gives to all but for the link") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(scene, lamp);
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const EntityId post  = createEntity(desk.ec, EntityKind::Empty, {});
    desk.state.document.commands.endGesture();
    const auto keeper = [&](EntityId of) -> const EditorPrefabs::Lamplighter& { return lamplighterOf(scene, of); };
    const auto overridden = [&] {
        std::vector<std::string> fields;
        for (const PrefabOverride& entry : scene.get<PrefabInstance>(other).overrides) fields.push_back(entry.field);
        return fields;
    };

    changeLamplighter(desk, other, [](EditorPrefabs::Lamplighter& edited) { edited.seconds = 2.5f; });
    changeLamplighter(desk, other, [&](EditorPrefabs::Lamplighter& edited) { edited.waitsAt = post; });
    CHECK(overridden() == std::vector<std::string>{"Lamplighter.seconds", "Lamplighter.waitsAt"});
    undo(desk.ec);
    CHECK(!keeper(other).waitsAt);
    redo(desk.ec);
    CHECK(keeper(other).waitsAt == post);
    PrefabOverrides::revert(desk.ec, other, "Script", "Lamplighter.seconds");
    CHECK(keeper(other).seconds == 1.0f);
    CHECK(keeper(other).waitsAt == post);
    undo(desk.ec);
    CHECK(keeper(other).seconds == 2.5f);

    REQUIRE(applyToPrefab(desk.ec, other));
    CHECK(keeper(lamp).seconds == 2.5f);
    CHECK(!keeper(lamp).waitsAt);
    CHECK(keeper(other).waitsAt == post);
    CHECK(overridden() == std::vector<std::string>{"Lamplighter.waitsAt"});

    // The prefab lacks a second one, so what is changed in it is no override.
    EditorActions::addBehavior(desk.ec, {other}, "Lamplighter");
    CHECK(desk.said("'Lamplighter' is not stored in the scene"));
    {
        EditScope<ScriptComponent> script(desk.ec, other, "Edit Behavior");
        static_cast<EditorPrefabs::Lamplighter&>(*script->behaviors.back()).seconds = 9.0f;
    }
    CHECK(overridden() == std::vector<std::string>{"Lamplighter.waitsAt"});
}

TEST("a link to a part deleted before an Apply is the prefab's and no override, and a link of the instance's own stays its own when what it names is deleted") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(scene, lamp).waitsAt = bulbOf(scene, lamp);
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const EntityId post  = createEntity(desk.ec, EntityKind::Empty, {});
    desk.state.document.commands.endGesture();
    const auto waitsAt = [&](EntityId of) { return lamplighterOf(scene, of).waitsAt; };
    const auto wait = [&](EntityId of, EntityId at) {
        changeLamplighter(desk, of, [&](EditorPrefabs::Lamplighter& edited) { edited.waitsAt = at; });
    };

    wait(other, post);
    deleteEntity(scene, desk.state, post);
    REQUIRE(applyToPrefab(desk.ec, other));
    CHECK(waitsAt(lamp) == bulbOf(scene, lamp));
    PrefabOverrides::revertAll(desk.ec, other);
    CHECK(waitsAt(other) == bulbOf(scene, other));

    deleteEntity(scene, desk.state, bulbOf(scene, lamp));
    REQUIRE(applyToPrefab(desk.ec, lamp));
    CHECK(scene.get<PrefabInstance>(lamp).overrides.empty());
    const EntityId shade = addTo(desk, other);
    wait(other, shade);
    REQUIRE(applyToPrefab(desk.ec, other));
    CHECK(waitsAt(lamp) == partOf(scene, lamp, scene.get<PrefabEntity>(shade).uid));
}

TEST("Apply builds the other instances again where they stand, each with its overrides, what was added to it and the id of a part that a Joint holds, and undo takes it all back with the file") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path file = openProject() / Roots::Folder::prefabs / "Lamp.json";
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId yard  = createEntity(desk.ec, EntityKind::Empty, {});
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const EntityId last  = createEntity(desk.ec, EntityKind::Empty, {});
    for (const EntityId child : {other, last}) HierarchyOperations::setParent(scene, child, yard);
    setIntensity(desk, other, 42.0f);
    const EntityId bulb  = bulbOf(scene, other);
    const EntityId frame = createEntity(desk.ec, EntityKind::Cube, {});
    Joint joint;
    joint.connected = bulb;
    addComponent(desk.ec, {frame}, joint, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();
    const EntityId sign = addTo(desk, bulb);

    turnRed(desk, lamp);
    const EntityId shade     = addTo(desk, lamp);
    const std::string before = readText(file);
    REQUIRE(applyToPrefab(desk.ec, lamp));
    CHECK(scene.get<Light>(other).color == RED);
    CHECK(scene.get<Light>(other).intensity == 42.0f);
    CHECK(scene.get<PrefabInstance>(other).overrides.size() == 1);
    CHECK(scene.get<Transform>(other).position == glm::vec3(4.0f, 0.0f, 0.0f));
    CHECK(HierarchyOperations::parentOf(scene, other) == yard);
    CHECK(scene.get<Hierarchy>(other).nextSibling() == last);
    CHECK(scene.get<Joint>(frame).connected == bulb);
    CHECK(bulbOf(scene, other) == bulb);
    CHECK(HierarchyOperations::parentOf(scene, sign) == bulb);
    const uint32_t uid = scene.get<PrefabEntity>(shade).uid;
    CHECK(partOf(scene, other, uid));

    const std::string applied = readText(file);
    for (int time = 0; time < 2; ++time) {
        undo(desk.ec);
        CHECK(holds(file, before));
        CHECK(scene.get<Light>(lamp).color == RED);
        CHECK(scene.get<PrefabInstance>(lamp).overrides.size() == 1);
        CHECK(scene.get<Light>(other).color != RED);
        CHECK(scene.get<Light>(other).intensity == 42.0f);
        CHECK(bulbOf(scene, other) == bulb);
        CHECK(HierarchyOperations::parentOf(scene, sign) == bulb);
        CHECK(!partOf(scene, other, uid));
        redo(desk.ec);
        CHECK(holds(file, applied));
        CHECK(scene.get<PrefabInstance>(lamp).overrides.empty());
        CHECK(scene.get<Light>(other).color == RED);
        CHECK(bulbOf(scene, other) == bulb);
        CHECK(partOf(scene, other, uid));
    }

    // The next Apply, from the other one, keeps what the first wrote.
    REQUIRE(applyToPrefab(desk.ec, other));
    CHECK(scene.get<Light>(lamp).color == RED);
    CHECK(scene.get<Light>(lamp).intensity == 42.0f);
    CHECK(scene.isAlive(shade));
}

TEST("undo and redo walk over an Apply to the first step and back, and an instance that comes back is as its file is then") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path file = openProject() / Roots::Folder::prefabs / "Lamp.json";
    Scene& scene = desk.scene();
    const auto step   = [&](EditorCommand command) { REQUIRE(runCommand(desk.ec, command)); };
    const auto remove = [&](EntityId id) {
        deleteEntity(scene, desk.state, id);
        desk.state.document.commands.endGesture();
    };
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId shade = addTo(desk, lamp);
    const EntityId frame = createEntity(desk.ec, EntityKind::Cube, {});
    addComponent(desk.ec, {frame}, Joint{}, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();
    const EntityId placed = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const EntityId gone   = placeLamp(desk, {8.0f, 0.0f, 0.0f});
    remove(gone);
    turnRed(desk, lamp);
    REQUIRE(applyToPrefab(desk.ec, lamp));
    const uint32_t uid  = scene.get<PrefabEntity>(shade).uid;
    const EntityId part = partOf(scene, placed, uid);
    REQUIRE(part);
    {
        EditScope<Joint> joint(desk.ec, frame, "Edit Joint");
        joint->connected = part;
    }
    desk.state.document.commands.endGesture();

    // The part that is new in the file took no slot that a step waits for.
    const size_t steps = desk.state.document.commands.undoDepth();
    for (size_t back = 0; back < steps; ++back) step(EditorCommand::Undo);
    CHECK(!scene.isAlive(lamp));
    CHECK(listPrefabs().empty());
    for (size_t again = 0; again < steps; ++again) step(EditorCommand::Redo);
    CHECK(!desk.said("skipped"));
    CHECK(!scene.isAlive(gone));
    CHECK(scene.get<Light>(placed).color == RED);
    CHECK(partOf(scene, placed, uid) == part);
    CHECK(scene.get<Joint>(frame).connected == part);

    remove(placed);
    setInFile(file, "intensity", 1234.5f);
    step(EditorCommand::Undo);
    CHECK(scene.get<Light>(placed).intensity == 1234.5f);
    CHECK(partOf(scene, placed, uid) == part);
}

TEST("the parts deleted from an instance come back by undo, but not a second time once its changed file has put them back") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path file = openProject() / Roots::Folder::prefabs / "Lamp.json";
    Scene& scene = desk.scene();
    const auto step   = [&](EditorCommand command) { REQUIRE(runCommand(desk.ec, command)); };
    const auto remove = [&](EntityId id) {
        deleteEntity(scene, desk.state, id);
        desk.state.document.commands.endGesture();
    };
    const EntityId lamp = makeLamp(desk, "Lamp");
    addTo(desk, bulbOf(scene, lamp));
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const EntityId bulb  = bulbOf(scene, other);
    const EntityId shade = scene.get<Hierarchy>(bulb).firstChild();
    REQUIRE(shade);
    for (const EntityId part : {shade, bulb}) remove(part);
    REQUIRE(!bulbOf(scene, other));

    turnRed(desk, lamp);
    REQUIRE(applyToPrefab(desk.ec, lamp));
    REQUIRE(bulbOf(scene, other));
    for (int back = 0; back < 4; ++back) step(EditorCommand::Undo);
    CHECK(bulbOf(scene, other) == bulb);
    CHECK(scene.get<Hierarchy>(bulb).firstChild() == shade);
    for (int again = 0; again < 2; ++again) step(EditorCommand::Redo);
    REQUIRE(!bulbOf(scene, other));

    remove(other);
    setInFile(file, "intensity", 1234.5f);
    step(EditorCommand::Undo);
    REQUIRE(bulbOf(scene, other));
    const size_t whole = scene.entityCount();
    for (int back = 0; back < 2; ++back) {
        step(EditorCommand::Undo);
        CHECK(scene.entityCount() == whole);
    }
    CHECK(desk.said("its prefab has put it back"));
}

TEST("a value changed or reverted while a part is deleted is undone with what names that part, so the next Apply writes the link too") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    const EntityId bulb = bulbOf(scene, lamp);
    Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(scene, lamp).waitsAt = bulb;
    scene.add(lamp, Joint{}).connected = bulb;
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    desk.state.document.commands.endGesture();
    const auto namesTheBulb = [&](EntityId of) {
        const EntityId part = bulbOf(scene, of);
        return part && lamplighterOf(scene, of).waitsAt == part && scene.get<Joint>(of).connected == part;
    };
    const size_t saved = desk.state.document.commands.undoDepth();

    deleteEntity(scene, desk.state, bulb);
    desk.state.document.commands.endGesture();
    changeLamplighter(desk, lamp, [](EditorPrefabs::Lamplighter& edited) { edited.seconds = 2.5f; });
    {
        EditScope<Joint> joint(desk.ec, lamp, "Edit Joint");
        joint->stiffness = 0.5f;
    }
    desk.state.document.commands.endGesture();
    REQUIRE(scene.get<PrefabInstance>(lamp).overrides.size() == 2);
    PrefabOverrides::revertAll(desk.ec, lamp);
    CHECK(scene.get<PrefabInstance>(lamp).overrides.empty());
    CHECK(lamplighterOf(scene, lamp).seconds == 1.0f);
    CHECK(scene.get<Joint>(lamp).stiffness == 1.0f);

    const size_t steps = desk.state.document.commands.undoDepth() - saved;
    for (int time = 0; time < 2; ++time) {
        for (size_t back = 0; back < steps; ++back) undo(desk.ec);
        CHECK(bulbOf(scene, lamp) == bulb);
        CHECK(namesTheBulb(lamp));
        if (time == 0) {
            for (size_t again = 0; again < steps; ++again) redo(desk.ec);
        }
    }
    REQUIRE(applyToPrefab(desk.ec, lamp));
    CHECK(namesTheBulb(placeLamp(desk, {4.0f, 0.0f, 0.0f})));
}

TEST("what undo brings back into an instance is a part of it only while the prefab has it, and else an addition that the scene stores") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId bulb = bulbOf(scene, lamp);
    REQUIRE(bulb);
    deleteEntity(scene, desk.state, bulb);
    desk.state.document.commands.endGesture();
    undo(desk.ec);
    CHECK(scene.has<PrefabEntity>(bulb));

    // Another program takes the bulb out of the file.
    redo(desk.ec);
    const std::filesystem::path file = root / Roots::Folder::prefabs / "Lamp.json";
    nlohmann::json doc = parseJson(readText(file));
    doc["entities"].erase(1);
    writeText(file, doc.dump());
    undo(desk.ec);
    REQUIRE(scene.isAlive(bulb));
    CHECK(!scene.has<PrefabEntity>(bulb));
    Reopened again(desk, root / Roots::Folder::scenes / "lamps.json");
    CHECK(again.scene.entityCount() == 2);
}

TEST("Apply over a prefab that another program changed is refused once, says what writes over it, and then writes, and undo writes over no such change") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    turnRed(desk, lamp);
    REQUIRE(applyToPrefab(desk.ec, lamp));
    desk.state.document.commands.endGesture();

    const std::filesystem::path file = root / Roots::Folder::prefabs / "Lamp.json";
    const std::string outside = readText(file) + "\n";
    writeText(file, outside);
    CHECK(!applyToPrefab(desk.ec, lamp));
    CHECK(desk.said("Lamp.json changed outside the editor since it was read: use Apply to Prefab again to write over it"));
    CHECK(holds(file, outside));
    CHECK(applyToPrefab(desk.ec, lamp));
    CHECK(!holds(file, outside));
    undo(desk.ec);
    CHECK(holds(file, outside));
    redo(desk.ec);
    CHECK(!holds(file, outside));

    // The other program writes the same again, over what the Apply wrote.
    writeText(file, outside);
    CHECK(!applyToPrefab(desk.ec, lamp));

    const std::string newer = outside + "\n";
    writeText(file, newer);
    undo(desk.ec);
    CHECK(holds(file, newer));
    CHECK(desk.said("prefabs/Lamp.json changed outside the editor since: the file stays as it is"));

    // Gone, there is nothing to write over.
    std::filesystem::remove(file);
    redo(desk.ec);
    CHECK(std::filesystem::exists(file));
}

TEST("an instance built again from its changed file drops the steps that would put a behavior or a component of the last build back, and keeps the rest") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path file = openProject() / Roots::Folder::prefabs / "Lamp.json";
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(scene, lamp);
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId other = placeLamp(desk, {4.0f, 0.0f, 0.0f});
    const size_t placed  = desk.state.document.commands.undoDepth();
    EditorActions::addBehavior(desk.ec, {other}, "Lamplighter");
    desk.state.document.commands.endGesture();
    addComponent(desk.ec, {other}, Rigidbody{}, "Rigidbody", "Add Rigidbody");
    desk.state.document.commands.endGesture();
    {
        EditScope<Rigidbody> body(desk.ec, other, "Edit Rigidbody");
        body->mass = 7.0f;
    }
    desk.state.document.commands.endGesture();
    setIntensity(desk, other, 42.0f);
    {
        EditScope<Transform> bulb(desk.ec, bulbOf(scene, other), "Move");
        bulb->position.x = 2.0f;
    }
    desk.state.document.commands.endGesture();
    REQUIRE(desk.state.document.commands.undoDepth() == placed + 5);

    deleteEntity(scene, desk.state, other);
    desk.state.document.commands.endGesture();
    setInFile(file, "color", {1.0f, 0.0f, 0.0f});
    REQUIRE(runCommand(desk.ec, EditorCommand::Undo));
    REQUIRE(scene.get<ScriptComponent>(other).behaviors.size() == 1);
    CHECK(!scene.has<Rigidbody>(other));
    CHECK(scene.get<Light>(other).intensity == 42.0f);
    CHECK(scene.get<Light>(other).color == RED);
    CHECK(scene.get<Transform>(bulbOf(scene, other)).position.x == 2.0f);
    CHECK(desk.state.document.commands.undoDepth() == placed + 1);

    // The overrides stay, and Revert takes them out.
    PrefabOverrides::revertAll(desk.ec, other);
    CHECK(scene.get<Light>(other).intensity == scene.get<Light>(lamp).intensity);
    CHECK(scene.get<Light>(other).color == RED);
    CHECK(scene.get<Transform>(bulbOf(scene, other)).position.x == 0.0f);
}

TEST("a prefab renamed is named so wherever its old name stood, and undo takes it back") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    const std::string was = "prefabs/Lamp.json";
    const std::string now = "prefabs/street/Post.json";
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId yard = makeLamp(desk, "Yard");
    Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(scene, yard).lamp.path = was;
    REQUIRE(saveAsPrefab(desk.ec, yard));
    PrefabRef& placed = Vkm::Engine::addBehavior<EditorPrefabs::Lamplighter>(scene, scene.createEntity()).lamp;
    placed.path = was;
    const std::filesystem::path saved = root / Roots::Folder::scenes / "lamps.json";
    REQUIRE(SceneSerializer::save(scene, desk.resources(), saved.string()));

    desk.state.document.selection.select(lamp);
    copySelection(desk.ec);
    desk.state.document.componentClipboard = std::string("a card's Copy");
    const PrefabOverride named{PrefabEntity::ROOT, "Script", "Lamplighter.lamp", {R"("prefabs/Lamp.json")"}};
    scene.get<PrefabInstance>(lamp).overrides.push_back(named);
    const EntityId untyped = scene.createEntity();
    scene.add(untyped, ScriptComponent{}).unknown.push_back({"Gone", {R"({"lamp":"prefabs/Lamp.json"})"}});

    const auto isNamed = [&](const std::string& name, const std::string& other) {
        CHECK(std::filesystem::exists(root / name));
        CHECK(!std::filesystem::exists(root / other));
        CHECK(scene.get<PrefabInstance>(lamp).source == name);
        CHECK(placed.path == name);
        const std::vector<std::pair<std::string, std::string>> texts = {
            {"the scene's file", readText(saved)},
            {"another prefab's file", readText(root / Roots::Folder::prefabs / "Yard.json")},
            {"an override", scene.get<PrefabInstance>(lamp).overrides.back().value.text},
            {"a behavior without its type", scene.get<ScriptComponent>(untyped).unknown.back().properties.text},
            {"what Copy took", desk.state.shell.entityClipboard->entities}
        };
        std::vector<std::string> stale;
        for (const auto& [where, text] : texts) {
            const bool follows = text.find("\"" + name + "\"") != std::string::npos;
            if (!follows || text.find("\"" + other + "\"") != std::string::npos) stale.push_back(where);
        }
        CHECK(stale == std::vector<std::string>{});
    };
    REQUIRE(renamePrefab(desk.ec, was, "prefabs/street/Post"));
    isNamed(now, was);
    CHECK(!desk.state.document.componentClipboard.has_value());
    REQUIRE(runCommand(desk.ec, EditorCommand::Undo));
    isNamed(was, now);

    // The renames wrote the yard's file, which is no change from outside.
    CHECK(applyToPrefab(desk.ec, yard));
}

TEST("a prefab stays in prefabs/, and is deleted only while nothing names it and no game plays") {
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
    CHECK(!renamePrefab(desk.ec, path, "assets/Lamp.json"));
    CHECK(desk.said("A prefab stays in prefabs"));
    desk.startPlay();
    CHECK(!renamePrefab(desk.ec, path, "Post"));
    CHECK(!deletePrefab(desk.ec, path));
    desk.stop();
    CHECK(deletePrefab(desk.ec, path));
    CHECK(!std::filesystem::exists(root / path));
    CHECK(desk.state.document.commands.undoDepth() == 0);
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

TEST("a part of an instance stays where its prefab has it, and what is put on one is the scene's, unless a component there made it") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    const EntityId bulb     = bulbOf(scene, lamp);
    const EntityId outsider = createEntity(desk.ec, EntityKind::Cube, {});
    desk.state.document.commands.endGesture();
    const std::string before = desk.sceneText();
    const size_t depth = desk.state.document.commands.undoDepth();
    const auto parentOf = [&](EntityId entity) { return HierarchyOperations::parentOf(scene, entity); };
    const auto stored   = [&] { return parseJson(desk.sceneText())["entities"].size(); };

    reparent(desk.ec, {bulb}, {}, "Reparent");
    desk.state.document.selection.select(bulb);
    groupSelection(scene, desk.state);
    CHECK(!saveAsPrefab(desk.ec, bulb));
    CHECK(desk.said("select 'Lamp', the instance root"));
    CHECK(changes(before, desk.sceneText()) == "");
    CHECK(desk.state.document.commands.undoDepth() == depth);

    reparent(desk.ec, {outsider}, {lamp, bulb}, "Reparent");
    CHECK(parentOf(outsider) == lamp);
    CHECK(scene.get<Hierarchy>(bulb).nextSibling() == outsider);
    const EntityId shade = addTo(desk, lamp);
    desk.state.document.selection.select(outsider);
    desk.state.document.selection.add(shade);
    groupSelection(scene, desk.state);
    CHECK(parentOf(parentOf(shade)) == lamp);
    CHECK(stored() == 4u);

    const EntityId holder = createEntity(desk.ec, EntityKind::Empty, {});
    reparent(desk.ec, {lamp}, {holder}, "Reparent");
    CHECK(parentOf(lamp) == holder);
    CHECK(!saveAsPrefab(desk.ec, holder));
    CHECK(desk.said("'Lamp' is a prefab of its own"));
    addComponent(desk.ec, {bulb}, Rigidbody{}, "Rigidbody", "Add Rigidbody");
    CHECK(scene.has<Rigidbody>(bulb));
    CHECK(desk.said("'Rigidbody' is not stored in the scene"));

    const SkeletonHandle rig = addRig(desk.resources());
    const EntityId walker    = addCharacter(scene, rig, addTurn(desk.resources(), "test:turn", 0.0f, 90.0f));
    REQUIRE(saveAsPrefab(desk.ec, walker));
    const size_t withWalker = stored();
    buildRagdoll(desk.ec, walker, walker, RagdollSettings{});
    CHECK(scene.has<Ragdoll>(walker));
    CHECK(desk.said("'Ragdoll' is not stored in the scene"));
    CHECK(stored() == withWalker);
}

TEST("Duplicate and Paste copy an instance with its overrides and additions, and what is copied with it names the copy's parts") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    setIntensity(desk, lamp, 42.0f);
    const EntityId bulb = bulbOf(scene, lamp);
    const EntityId sign = addTo(desk, bulb);
    scene.add(sign, Joint{}).connected = bulb;
    const EntityId hook = createEntity(desk.ec, EntityKind::Empty, {});
    scene.add(hook, Joint{}).connected = bulb;
    for (const bool pasted : {false, true}) {
        desk.state.document.selection.select(lamp);
        desk.state.document.selection.add(hook);
        if (pasted) {
            copySelection(desk.ec);
            paste(desk.ec);
        } else {
            duplicateSelection(desk.ec);
        }
        desk.state.document.commands.endGesture();
        const std::vector<EntityId> made = desk.state.document.selection.entities();
        REQUIRE(made.size() == 2);
        const EntityId copy = made[0];
        REQUIRE(copy != lamp);
        CHECK(scene.get<PrefabInstance>(copy).overrides.size() == 1);
        CHECK(scene.get<Light>(copy).intensity == 42.0f);
        const EntityId part = bulbOf(scene, copy);
        REQUIRE(part);
        CHECK(scene.has<PrefabEntity>(part));
        CHECK(scene.get<Joint>(made[1]).connected == part);
        const EntityId added = bulbOf(scene, part);
        REQUIRE(added);
        CHECK(!scene.has<PrefabEntity>(added));
        CHECK(scene.get<Joint>(added).connected == part);
    }

    // The copy of a part is an addition beside it.
    desk.state.document.selection.select(bulb);
    duplicateSelection(desk.ec);
    desk.state.document.commands.endGesture();
    const EntityId beside = desk.state.document.selection.active();
    REQUIRE(beside != bulb);
    CHECK(HierarchyOperations::parentOf(scene, beside) == lamp);
    CHECK(!scene.has<PrefabEntity>(beside));

    const std::string whole = desk.sceneText();
    deleteEntity(scene, desk.state, lamp);
    desk.state.document.commands.endGesture();
    undo(desk.ec);
    CHECK(changes(whole, desk.sceneText()) == "");
}

TEST("Unpack keeps the entities and what names them, and the scene stores them instead of the prefab") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const EntityId lamp = makeLamp(desk, "Lamp");
    REQUIRE(saveAsPrefab(desk.ec, lamp));
    setIntensity(desk, lamp, 42.0f);
    const EntityId bulb  = bulbOf(desk.scene(), lamp);
    const EntityId frame = createEntity(desk.ec, EntityKind::Cube, {});
    Joint joint;
    joint.connected = bulb;
    addComponent(desk.ec, {frame}, joint, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();

    unpackPrefab(desk.ec, lamp);
    desk.state.document.commands.endGesture();
    CHECK(desk.scene().get<Light>(lamp).intensity == 42.0f);

    std::filesystem::remove(root / Roots::Folder::prefabs / "Lamp.json");
    Reopened again(desk, root / Roots::Folder::scenes / "lamps.json");
    CHECK(again.intensityOf("Lamp") == 42.0f);
    int parts = 0;
    again.scene.forEachEntity([&](EntityId) { ++parts; });
    CHECK(parts == 3);

    const auto holdsBulb = [&] {
        const EntityId held = desk.scene().get<Joint>(frame).connected;
        return desk.scene().isAlive(held) && held.slot() == bulb.slot();
    };
    for (int time = 0; time < 2; ++time) {
        CHECK(!desk.scene().has<PrefabInstance>(lamp));
        CHECK(holdsBulb());
        undo(desk.ec);
        CHECK(desk.scene().has<PrefabInstance>(lamp));
        CHECK(holdsBulb());
        redo(desk.ec);
    }
}

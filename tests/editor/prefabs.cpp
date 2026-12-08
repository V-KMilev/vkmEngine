// The prefab workflow: Save as Prefab, Apply, Revert All and Unpack.

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "actions/component_actions.h"
#include "actions/copy_parent.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/prefab_actions.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/light/light.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/hierarchy_operations.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_serializer.h"
#include "undo/component_edit.h"
#include "undo/prefab_overrides.h"

#include "editor/desk.h"
#include "harness/check.h"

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
    undo(desk.scene(), desk.state);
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
    undo(desk.scene(), desk.state);
    CHECK(overrides().empty());
    CHECK(desk.scene().get<Light>(lamp).intensity == authored);
    redo(desk.scene(), desk.state);
    CHECK(overrides().size() == 1);

    PrefabOverrides::revertAll(desk.ec, lamp);
    CHECK(overrides().empty());
    CHECK(desk.scene().get<Light>(lamp).intensity == authored);
    undo(desk.scene(), desk.state);
    CHECK(desk.scene().get<Light>(lamp).intensity == authored + 5.0f);

    REQUIRE(saveAsPrefab(desk.ec, lamp));
    CHECK(overrides().empty());
    rename(desk, other, "Other");
    Reopened again(desk, root / Roots::Folder::scenes / "lamps.json");
    CHECK(again.intensityOf("Lamp") == authored + 5.0f);
    CHECK(again.intensityOf("Other") == authored + 5.0f);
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
    reparent(desk.ec, outsider, {bulb}, "Reparent");
    reparent(desk.ec, bulb, {}, "Reparent");
    desk.state.document.selection.select(bulb);
    groupSelection(scene, desk.state);
    CHECK(!saveAsPrefab(desk.ec, bulb));
    CHECK(desk.said("Save as Prefab on 'Lamp'"));
    CHECK(changes(before, desk.sceneText()) == "");
    CHECK(desk.state.document.commands.undoDepth() == depth);

    // Adding a component to an entity inside works, and the toast says it is not stored in the scene.
    reparent(desk.ec, lamp, {outsider}, "Reparent");
    CHECK(scene.get<Hierarchy>(lamp).parent() == outsider);
    addComponent(desk.ec, bulb, Rigidbody{}, "Rigidbody", "Add Rigidbody");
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
    undo(scene, desk.state);

    const std::string whole = desk.sceneText();
    deleteEntity(scene, desk.state, copy);
    desk.state.document.commands.endGesture();
    undo(scene, desk.state);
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

    undo(desk.scene(), desk.state);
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
    addComponent(desk.ec, frame, joint, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();

    unpackPrefab(desk.ec, lamp);
    desk.state.document.commands.endGesture();
    const auto holdsBulb = [&] {
        const EntityId held = scene.get<Joint>(frame).connected;
        return scene.isAlive(held) && held.slot() == bulb.slot();
    };
    for (int time = 0; time < 2; ++time) {
        undo(scene, desk.state);
        CHECK(holdsBulb());
        redo(scene, desk.state);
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
    for (const EntityId frame : frames) addComponent(desk.ec, frame, Joint{}, "Joint", "Add Joint");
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

    for (int step = 0; step < 3; ++step) undo(scene, desk.state);
    REQUIRE(!scene.isAlive(placed));
    for (int step = 0; step < 3; ++step) redo(scene, desk.state);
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
    nlohmann::json doc    = nlohmann::json::parse(readText(file));
    nlohmann::json gained = doc["entities"].back();
    gained["uid"]  = doc["nextUid"];
    doc["nextUid"] = doc["nextUid"].get<int>() + 1;
    doc["entities"].push_back(gained);
    writeText(file, doc.dump());
    desk.stop();

    CHECK(entityIds(scene) == atPlay);
    CHECK(desk.state.document.commands.undoDepth() == depth);
    CHECK(!desk.said("Undo history cleared"));
    undo(scene, desk.state);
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
    undo(scene, desk.state);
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

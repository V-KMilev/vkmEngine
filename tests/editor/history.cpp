// The editor's history of edits, its gestures and its memory target.

#include <filesystem>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "actions/animation_actions.h"
#include "actions/asset_actions.h"
#include "actions/clipboard_actions.h"
#include "actions/component_actions.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "system/physics/authoring/ragdoll_build.h"
#include "system/terrain/terrain_brush.h"
#include "ui/rows.h"
#include "undo/asset_commands.h"
#include "undo/command_stack.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/rig.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;

namespace {

void moveTo(Desk& desk, EntityId id, float x) {
    {
        EditScope<Transform> pose(desk.ec, id, "Edit Transform");
        pose->position.x = x;
    }
    desk.state.document.commands.endGesture();
}

class Holding : public Command {
    public:
        Holding(const char* label, size_t bytes) : m_label(label), m_bytes(bytes) {}
        ~Holding() override = default;

        Holding(const Holding& other) = delete;
        Holding& operator=(const Holding& other) = delete;

        Holding(Holding && other) = delete;
        Holding& operator=(Holding && other) = delete;

    public:
        void redo(Scene&, EditorState&) override {}
        void undo(Scene&, EditorState&) override {}
        const char* label() const override { return m_label; }
        size_t bytes() const override { return m_bytes; }

    private:
        const char* m_label;
        size_t      m_bytes;
};

std::string labelOf(const CommandStack& history, size_t back) {
    const char* label = history.undoLabel(back);
    return label ? label : "";
}

TerrainHandle addTerrain(ResourceManager& resources, uint32_t resolution) {
    TerrainAsset terrain;
    terrain.resolution = resolution;
    terrain.heights.assign(terrain.vertexCount(), 0.0f);
    terrain.weights.assign(terrain.vertexCount() * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    terrain.foliage.emplace_back().density.assign(terrain.vertexCount(), 0);
    return resources.add(std::move(terrain), "assets/terrain/" + std::to_string(resolution) + ".terrain");
}

} // namespace

TEST("every edit is one step, which undo takes back to the scene as it was and redo makes again until another edit") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    // There before the first step, like a character from a loaded scene.
    const SkeletonHandle rig = addRig(resources);
    const EntityId walker    = addCharacter(scene, rig, addTurn(resources, "test:turn", 0.0f, 90.0f));

    std::vector<std::string> seen = {desk.sceneText()};
    const auto done = [&] {
        desk.state.document.commands.endGesture();
        seen.push_back(desk.sceneText());
    };

    const EntityId cube = createEntity(desk.ec, EntityKind::Cube, {});
    done();
    const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight, {});
    done();
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube, {});
    done();
    moveTo(desk, cube, 3.0f);
    seen.push_back(desk.sceneText());
    reparent(desk.ec, {lamp}, {cube}, "Reparent");
    done();
    addComponent(desk.ec, {cube}, Rigidbody{}, "Rigidbody", "Add Rigidbody");
    done();
    addComponent(desk.ec, {crate}, Rigidbody{}, "Rigidbody", "Add Rigidbody");
    done();
    Rigidbody heavy;
    heavy.mass = 9.0f;
    desk.state.document.selection.select(cube);
    desk.state.document.selection.add(crate);
    pasteValues(desk.ec, heavy, "Paste Values");
    done();
    removeComponent<Rigidbody>(desk.ec, {crate}, "Rigidbody", "Remove Rigidbody");
    done();
    Environment env = scene.environment();
    env.weather.fog = 0.5f;
    setSceneValue(desk.ec, env, "Edit Weather");
    done();
    PhysicsSettings physics = scene.physics();
    physics.gravity.y = -3.0f;
    setSceneValue(desk.ec, physics, "Edit Physics");
    done();
    // Set a key as the Animation panel does, then move the card's playhead to a time that gives a new pose.
    Animation clip;
    clip.position.setKeyframe(0.0f, glm::vec3(0.0f));
    clip.position.setKeyframe(1.0f, glm::vec3(2.0f, 7.0f, 0.0f));
    addComponent(desk.ec, {cube}, clip, "Animation", "Add Animation");
    done();
    AnimationEdit keyed{scene.get<Animation>(cube), scene.get<Transform>(cube)};
    keyed.anim.position.setKeyframe(0.5f, glm::vec3(0.0f, 4.0f, 0.0f));
    keyed.keyed = true;
    editAnimation(desk.ec, cube, keyed, "Edit Animation");
    done();
    scene.get<Animation>(cube).time = 1.0f;
    poseAtPlayhead(desk.ec, cube, "Scrub Animation");
    done();
    buildRagdoll(desk.ec, walker, walker, RagdollSettings{});
    CHECK(scene.has<Ragdoll>(walker));
    done();
    clearRagdoll(desk.ec, walker);
    done();
    desk.state.document.selection.select(cube);
    duplicateSelection(desk.ec);
    const EntityId copy = desk.state.document.selection.active();
    done();
    // Two under different parents, which undo puts back under their own.
    desk.state.document.selection.select(lamp);
    desk.state.document.selection.add(scene.get<Hierarchy>(copy).firstChild());
    groupSelection(scene, desk.state);
    done();
    desk.state.document.selection.select(cube);
    copySelection(desk.ec);
    paste(desk.ec);
    done();
    desk.state.document.selection.select(cube);
    deleteSelection(scene, desk.state);
    done();
    CHECK(!scene.isAlive(cube));
    REQUIRE(desk.state.document.commands.undoDepth() == seen.size() - 1);

    desk.state.document.commands.markSaved();
    for (size_t step = seen.size() - 1; step > 0; --step) {
        undo(desk.ec);
        CHECK(changes(seen[step - 1], desk.sceneText()) == "");
    }
    CHECK(desk.state.document.commands.isDirty());
    CHECK(!desk.state.document.commands.canUndo());
    for (size_t step = 1; step < seen.size(); ++step) {
        redo(desk.ec);
        CHECK(changes(seen[step], desk.sceneText()) == "");
    }

    undo(desk.ec);
    CHECK(desk.state.document.commands.canRedo());
    moveTo(desk, cube, 5.0f);
    CHECK(!desk.state.document.commands.canRedo());
    undo(desk.ec);
    CHECK(changes(seen[seen.size() - 2], desk.sceneText()) == "");
}

TEST("a frame of the Animation panel that sets no key takes only the clip's head and play state") {
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId id = createEntity(desk.ec, EntityKind::Cube, {});
    Animation clip;
    clip.position.setKeyframe(0.0f, glm::vec3(0.0f));
    clip.position.setKeyframe(1.0f, glm::vec3(2.0f, 0.0f, 0.0f));
    addComponent(desk.ec, {id}, clip, "Animation", "Add Animation");
    desk.state.document.commands.endGesture();
    const size_t depth = desk.state.document.commands.undoDepth();

    // A key changed in the frame's copy, which the panel did not report, stays out of the world.
    AnimationEdit head{scene.get<Animation>(id), scene.get<Transform>(id)};
    head.anim.time    = 0.5f;
    head.anim.playing = true;
    head.anim.position.setKeyframe(0.5f, glm::vec3(9.0f));
    editAnimation(desk.ec, id, head, "Scrub Animation");

    const Animation& now = scene.get<Animation>(id);
    CHECK(now.time == 0.5f);
    CHECK(now.playing);
    CHECK(now.position.keyframes.size() == 2);
    CHECK(desk.state.document.commands.undoDepth() == depth);
}

TEST("the scene shows as saved exactly while it is as its file, whatever steps are undone, redone or dropped") {
    const std::filesystem::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    CommandStack& history = desk.state.document.commands;
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube, {});
    moveTo(desk, cube, 1.0f);
    desk.session.saveAs(desk.ec.frame, desk.state, (root / Roots::Folder::scenes / "level.json").string());
    REQUIRE(!history.isDirty());

    moveTo(desk, cube, 2.0f);
    CHECK(history.isDirty());
    undo(desk.ec);
    CHECK(!history.isDirty());
    undo(desk.ec);
    CHECK(history.isDirty());
    redo(desk.ec);
    CHECK(!history.isDirty());

    // Creating a material makes no step, so undo alone cannot bring the scene back to its file.
    createNewMaterial(desk.resources(), desk.state);
    moveTo(desk, cube, 3.0f);
    undo(desk.ec);
    CHECK(history.isDirty());

    const auto rename = [&](const char* name) {
        {
            EditScope<Name> named(desk.ec, cube, "Rename");
            *named = makeName(name);
        }
        history.endGesture();
    };
    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(!history.isDirty());
    const size_t depth = history.undoDepth();
    // The newest step is then that of the save again, but the cube keeps its new name.
    rename("Crate");
    history.forget({cube});
    CHECK(history.undoDepth() == depth);
    CHECK(history.isDirty());

    rename("Box");
    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(!history.isDirty());
    history.forget({cube});
    CHECK(history.undoDepth() == depth);
    CHECK(!history.isDirty());
}

TEST("the history keeps the newest steps that fit its target, always the last one, and counts those that play puts aside") {
    constexpr size_t QUARTER = CommandStack::HISTORY_BYTES / 4;
    CommandStack history;
    for (const char* label : {"first", "second", "third", "fourth", "fifth", "sixth"}) {
        history.push(std::make_unique<Holding>(label, QUARTER));
    }
    CHECK(history.undoDepth() == 4);
    CHECK(labelOf(history, 0) == "sixth");
    CHECK(labelOf(history, 3) == "third");

    history.push(std::make_unique<Holding>("large", CommandStack::HISTORY_BYTES + 1));
    CHECK(history.undoDepth() == 1);
    CHECK(labelOf(history, 0) == "large");
    history.push(std::make_unique<Holding>("authored", 2 * QUARTER));
    CHECK(history.undoDepth() == 1);
    CHECK(labelOf(history, 0) == "authored");

    history.park();
    for (const char* label : {"seventh", "eighth", "ninth"}) {
        history.push(std::make_unique<Holding>(label, QUARTER));
    }
    CHECK(history.undoDepth() == 2);
    CHECK(labelOf(history, 1) == "eighth");
    history.unpark();
    CHECK(history.undoDepth() == 1);
    CHECK(labelOf(history, 0) == "authored");
    CHECK(countInLog("older steps are dropped") == 1);
}

TEST("a brush stroke of more regions than the commits a reader may miss is undone and redone as one change each, which says every region") {
    Bench bench;
    openProject();
    ResourceManager& resources  = bench.desk.resources();
    const TerrainHandle handle  = addTerrain(resources, 65);
    const TerrainAsset& terrain = resources.get(handle);
    std::vector<TerrainStrokeCommand::Stroke> strokes;
    while (strokes.size() <= Resource::KEPT_CHANGES) {
        // One vertex each, with no two side by side.
        const int at = static_cast<int>(strokes.size());
        const int i  = 2 * (at % 32), j = 2 * (at / 32);
        const GridRegion region{i, j, i, j};
        const auto patch = TerrainStrokeCommand::Patch::cut(terrain, region);
        strokes.push_back({region, patch, patch});
    }
    const size_t regions = strokes.size();
    TerrainStrokeCommand step(resources, handle, std::move(strokes), "Raise");

    const auto saysEach = [&](const auto& move) {
        const uint64_t was = terrain.version();
        move();
        const auto said = terrain.changedSince(was);
        return terrain.version() == was + 1 && said && said->size() == regions;
    };
    CHECK(saysEach([&] { step.undo(bench.desk.scene(), bench.desk.state); }));
    CHECK(saysEach([&] { step.redo(bench.desk.scene(), bench.desk.state); }));
}

TEST("a drag is one step, and the next drag of the same field is another") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId cube = scene.createEntity();
    scene.add(cube, Transform{});
    const MaterialHandle paint = desk.resources().add(MaterialAsset{}, "paint");

    // A step in each of ten frames, as the gizmo and the cards push them.
    const auto drag = [&](float from, float to) {
        for (int frame = 1; frame <= 10; ++frame) {
            EditScope<Transform> pose(desk.ec, cube, "Move");
            pose->position.x = from + (to - from) * frame / 10.0f;
        }
        desk.state.document.commands.endGesture();
    };
    const auto slide = [&](float to) {
        for (int frame = 1; frame <= 10; ++frame) {
            const MaterialAsset before(desk.resources().get(paint));
            MaterialAsset& live = desk.resources().edit(paint);
            live.roughness = before.roughness + (to - before.roughness) * frame / 10.0f;
            desk.resources().commit(paint);
            desk.state.document.commands.push(
                std::make_unique<MaterialEditCommand>(desk.resources(), paint, before, "Edit Material")
            );
        }
        desk.state.document.commands.endGesture();
    };

    drag(0.0f, 4.0f);
    drag(4.0f, 9.0f);
    slide(0.9f);
    CHECK(desk.state.document.commands.undoDepth() == 3);

    undo(desk.ec);
    CHECK_NEAR(desk.resources().get(paint).roughness, 0.5f, 1e-6f);
    undo(desk.ec);
    CHECK(scene.get<Transform>(cube).position.x == 4.0f);
    undo(desk.ec);
    CHECK(scene.get<Transform>(cube).position.x == 0.0f);
    redo(desk.ec);
    redo(desk.ec);
    redo(desk.ec);
    CHECK(scene.get<Transform>(cube).position.x == 9.0f);
    CHECK_NEAR(desk.resources().get(paint).roughness, 0.9f, 1e-6f);
}

TEST("a value that is typed is one step, which is over once another field has the keyboard, be it one that changes nothing") {
    constexpr uint32_t FIELD = 1;
    constexpr uint32_t CHAT  = 2;
    Bench bench;
    Desk& desk = bench.desk;
    CommandStack& history = desk.state.document.commands;
    const EntityId id = desk.scene().createEntity();
    desk.scene().add(id, Transform{});
    const auto type = [&](float x) {
        EditScope<Transform> pose(desk.ec, id, "Edit Transform");
        pose->position.x = x;
    };

    history.followWidget(FIELD);
    for (const float x : {1.0f, 12.0f, 12.5f}) {
        type(x);
        history.followWidget(FIELD);
    }
    CHECK(history.undoDepth() == 1u);
    CHECK(history.inGesture());

    history.followWidget(CHAT);
    CHECK(!history.inGesture());
    type(3.0f);
    CHECK(history.undoDepth() == 2u);
    history.followWidget(0);
    CHECK(!history.inGesture());
}

TEST("an edit carried to every selected entity is one step, and a box's collider follows its scale") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    std::vector<EntityId> boxes;
    for (const float wide : {1.0f, 2.0f}) {
        boxes.push_back(scene.createEntity());
        Transform pose;
        pose.scale = {wide, 1.0f, 1.0f};
        scene.add(boxes.back(), pose);
        Collider collider;
        collider.parts[0].halfExtents = {0.5f * wide, 0.5f, 0.5f};
        scene.add(boxes.back(), collider);
        desk.state.document.selection.add(boxes.back());
    }
    const EntityId active = boxes.front();
    desk.state.document.selection.makeActive(active);

    // The Y of its scale from 1 to 3 over ten frames, one step a frame.
    SharedParts height;
    height.given.set(RowsDetail::firstPart<Transform, &Transform::scale>() + 1);
    for (int frame = 1; frame <= 10; ++frame) {
        Transform& pose     = scene.get<Transform>(active);
        const Transform was = pose;
        pose.scale.y = 1.0f + 2.0f * frame / 10.0f;
        const ComponentEdit<Transform> edit{scene, desk.resources(), active, was, pose, "Edit Transform"};
        desk.state.document.commands.push(
            editSelectionStep(edit, desk.state.document.selection.entities(), height)
        );
    }
    desk.state.document.commands.endGesture();

    // Each box keeps its own width and takes the new height, and its collider follows.
    CHECK(desk.state.document.commands.undoDepth() == 1);
    CHECK_NEAR(scene.get<Collider>(boxes[0]).parts[0].halfExtents, glm::vec3(0.5f, 1.5f, 0.5f), 1e-5f);
    CHECK_NEAR(scene.get<Collider>(boxes[1]).parts[0].halfExtents, glm::vec3(1.0f, 1.5f, 0.5f), 1e-5f);
    undo(desk.ec);
    CHECK(scene.get<Transform>(boxes[1]).scale == glm::vec3(2.0f, 1.0f, 1.0f));
    CHECK(scene.get<Collider>(boxes[0]).parts[0].halfExtents == glm::vec3(0.5f, 0.5f, 0.5f));
    CHECK(scene.get<Collider>(boxes[1]).parts[0].halfExtents == glm::vec3(1.0f, 0.5f, 0.5f));
    redo(desk.ec);
    CHECK_NEAR(scene.get<Collider>(boxes[1]).parts[0].halfExtents, glm::vec3(1.0f, 1.5f, 0.5f), 1e-5f);

    // The collider's parts are relative to the entity.
    Transform& pose     = scene.get<Transform>(active);
    const Transform was = pose;
    pose.position.x = 4.0f;
    const Collider before = scene.get<Collider>(active);
    desk.state.document.commands.push(
        transformStep({scene, desk.resources(), active, was, pose, "Edit Transform"})
    );
    CHECK(scene.get<Collider>(active).parts[0].halfExtents == before.parts[0].halfExtents);
}

TEST("undo brings a deleted entity back as the same one, with all it held, for whatever names it, in play too") {
    // A component of the game's own, which the scene format has no row for.
    struct Tally {
        int count = 0;
    };
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    CommandStack& history = desk.state.document.commands;
    const EntityId frame = createEntity(desk.ec, EntityKind::Cube, {});
    addComponent(desk.ec, {frame}, Joint{}, "Joint", "Add Joint");
    history.endGesture();
    const EntityId door = createEntity(desk.ec, EntityKind::Cube, {});
    history.endGesture();
    {
        EditScope<Joint> joint(desk.ec, frame, "Edit Joint");
        joint->connected = door;
    }
    history.endGesture();
    moveTo(desk, door, 2.0f);
    scene.get<Joint>(frame).resolvedDistance = 2.5f;
    const auto joined = [&] { return scene.isAlive(door) && scene.get<Joint>(frame).connected == door; };

    deleteEntity(scene, desk.state, door);
    history.endGesture();
    undo(desk.ec);
    REQUIRE(joined());
    CHECK(scene.get<Joint>(frame).resolvedDistance == 2.5f);
    CHECK(scene.get<Transform>(door).position.x == 2.0f);
    undo(desk.ec);
    CHECK(scene.get<Transform>(door).position.x != 2.0f);
    undo(desk.ec);
    undo(desk.ec);
    CHECK(!scene.isAlive(door));
    redo(desk.ec);
    redo(desk.ec);
    REQUIRE(joined());

    desk.startPlay();
    scene.add(door, Tally{7});
    deleteEntity(scene, desk.state, door);
    history.endGesture();
    scene.createEntity();
    undo(desk.ec);
    REQUIRE(joined());
    CHECK(scene.has<Mesh>(door));
    REQUIRE(scene.has<Tally>(door));
    CHECK(scene.get<Tally>(door).count == 7);
}

TEST("an edit made through a scope settles what it leaves, as a card's does: a body edited wakes") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube, {});
    addComponent(desk.ec, {crate}, Rigidbody{}, "Rigidbody", "Add Rigidbody");
    scene.get<Rigidbody>(crate).sleeping = true;
    {
        EditScope<Rigidbody> body(desk.ec, crate, "Edit Rigidbody");
        body->mass = 5.0f;
    }
    CHECK(!scene.get<Rigidbody>(crate).sleeping);
}

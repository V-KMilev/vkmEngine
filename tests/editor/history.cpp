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
#include "ecs/component/light/light.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/ui/ui_slider.h"
#include "ecs/hierarchy_operations.h"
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

struct Hinge {
    EntityId door;
    EntityId frame;
};

Hinge makeHinge(Desk& desk) {
    Hinge hinge;
    hinge.door  = createEntity(desk.ec, EntityKind::Cube);
    hinge.frame = createEntity(desk.ec, EntityKind::Cube);
    Joint joint;
    joint.connected = hinge.door;
    addComponent(desk.ec, {hinge.frame}, joint, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();
    return hinge;
}

bool joined(const Scene& scene, const Hinge& hinge) {
    const Joint* joint = scene.tryGet<Joint>(hinge.frame);
    return joint && scene.isAlive(hinge.door) && joint->connected == hinge.door;
}

void connect(Desk& desk, const Hinge& hinge, EntityId body) {
    {
        EditScope<Joint> joint(desk.ec, hinge.frame, "Edit Joint");
        joint->connected = body;
    }
    desk.state.document.commands.endGesture();
}

void bringBackDoor(Desk& desk, const Hinge& hinge) {
    deleteEntity(desk.scene(), desk.state, hinge.door);
    desk.state.document.commands.endGesture();
    undo(desk.ec);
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

size_t patchBytes(const TerrainStrokeCommand::Patch& patch) {
    size_t bytes = patch.heights.capacity() * sizeof(float) + patch.weights.capacity();
    bytes += patch.density.capacity() * sizeof(std::vector<uint8_t>);
    for (const std::vector<uint8_t>& layer : patch.density) bytes += layer.capacity();
    return bytes;
}

} // namespace

TEST("every door the UI writes the world through is one step, which undo takes back to the scene as it was and redo makes again") {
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

    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    done();
    const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight);
    done();
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube);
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
    env.fog.enabled = !env.fog.enabled;
    setSceneValue(desk.ec, env, "Edit Volumetric Fog");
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
    done();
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
}

TEST("a frame of the Animation panel that sets no key takes only the clip's head and play state") {
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId id = createEntity(desk.ec, EntityKind::Cube);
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

TEST("a new edit after an undo drops what was undone") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    moveTo(desk, cube, 1.0f);
    moveTo(desk, cube, 2.0f);

    undo(desk.ec);
    CHECK(desk.state.document.commands.canRedo());
    moveTo(desk, cube, 5.0f);

    CHECK(!desk.state.document.commands.canRedo());
    redo(desk.ec);
    CHECK(desk.scene().get<Transform>(cube).position.x == 5.0f);
    undo(desk.ec);
    CHECK(desk.scene().get<Transform>(cube).position.x == 1.0f);
}

TEST("undo or redo back to where the scene was saved shows it saved, but not past a change no step holds") {
    const std::filesystem::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    moveTo(desk, cube, 1.0f);
    desk.session.saveAs(desk.ec.frame, desk.state, (root / Roots::Folder::scenes / "level.json").string());
    REQUIRE(!desk.state.document.commands.isDirty());

    moveTo(desk, cube, 2.0f);
    CHECK(desk.state.document.commands.isDirty());
    undo(desk.ec);
    CHECK(!desk.state.document.commands.isDirty());
    undo(desk.ec);
    CHECK(desk.state.document.commands.isDirty());
    redo(desk.ec);
    CHECK(!desk.state.document.commands.isDirty());

    // Creating a material makes no step, so undo alone cannot bring the scene back to its file.
    createNewMaterial(desk.resources(), desk.state);
    moveTo(desk, cube, 3.0f);
    undo(desk.ec);
    CHECK(desk.state.document.commands.isDirty());
}

TEST("steps that are dropped leave an unsaved scene unsaved, and a saved one saved") {
    const std::filesystem::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    CommandStack& history = desk.state.document.commands;
    const EntityId moved = createEntity(desk.ec, EntityKind::Cube);
    history.endGesture();
    const EntityId still = createEntity(desk.ec, EntityKind::Cube);
    history.endGesture();
    desk.session.saveAs(desk.ec.frame, desk.state, (root / Roots::Folder::scenes / "level.json").string());
    REQUIRE(!history.isDirty());

    // The newest step is now that of the save again, but the cube stays where it was moved.
    moveTo(desk, moved, 2.0f);
    history.forget({moved});
    CHECK(history.undoDepth() == 1);
    CHECK(history.isDirty());

    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(!history.isDirty());
    history.forget({still});
    CHECK(history.undoDepth() == 0);
    CHECK(!history.isDirty());
}

TEST("the history keeps the newest steps while they hold no more than its target, and lets the oldest go, saying so once") {
    constexpr size_t QUARTER = CommandStack::HISTORY_BYTES / 4;
    CommandStack history;
    for (const char* label : {"first", "second", "third", "fourth", "fifth", "sixth"}) {
        history.push(std::make_unique<Holding>(label, QUARTER));
    }
    CHECK(history.undoDepth() == 4);
    CHECK(labelOf(history, 0) == "sixth");
    CHECK(labelOf(history, 3) == "third");
    CHECK(countInLog("older steps are dropped") == 1);
}

TEST("a step holding more than the history's target is kept alone, the newest whatever it holds") {
    CommandStack history;
    history.push(std::make_unique<Holding>("small", 1));
    history.push(std::make_unique<Holding>("large", CommandStack::HISTORY_BYTES + 1));
    CHECK(history.undoDepth() == 1);
    CHECK(labelOf(history, 0) == "large");

    history.push(std::make_unique<Holding>("next", 1));
    CHECK(history.undoDepth() == 1);
    CHECK(labelOf(history, 0) == "next");
    CHECK(countInLog("older steps are dropped") == 1);
}

TEST("a play session's history keeps under the target with the authored one it parks, which comes back whole") {
    constexpr size_t QUARTER = CommandStack::HISTORY_BYTES / 4;
    CommandStack history;
    history.push(std::make_unique<Holding>("authored", 2 * QUARTER));
    history.park();
    for (const char* label : {"first", "second", "third"}) {
        history.push(std::make_unique<Holding>(label, QUARTER));
    }
    CHECK(history.undoDepth() == 2);
    CHECK(labelOf(history, 1) == "second");

    history.unpark();
    CHECK(history.undoDepth() == 1);
    CHECK(labelOf(history, 0) == "authored");
}

TEST("a terrain's step holds its grids: more for a larger terrain, and the world it leaves once undone") {
    Bench bench;
    openProject();
    ResourceManager& resources = bench.desk.resources();
    const TerrainHandle small  = addTerrain(resources, 33);
    const TerrainHandle large  = addTerrain(resources, 65);
    TerrainEditCommand smallStep(resources, small, TerrainAsset(resources.get(small)), "Edit Terrain");
    TerrainEditCommand largeStep(resources, large, TerrainAsset(resources.get(large)), "Edit Terrain");

    // For each vertex: a height, four layer shares and a plant density.
    const size_t vertexBytes = sizeof(float) + TerrainAsset::WEIGHTS_PER_VERTEX + 1;
    CHECK(largeStep.bytes() - smallStep.bytes() == (65 * 65 - 33 * 33) * vertexBytes);

    const size_t done = largeStep.bytes();
    largeStep.undo(bench.desk.scene(), bench.desk.state);
    CHECK(largeStep.bytes() - done == 65 * 65 * vertexBytes + sizeof(TerrainFoliage));
}

TEST("a brush stroke's step holds the patches it cut, before and after, of each region it touched") {
    Bench bench;
    openProject();
    ResourceManager& resources  = bench.desk.resources();
    const TerrainHandle handle  = addTerrain(resources, 65);
    const TerrainAsset& terrain = resources.get(handle);
    std::vector<TerrainStrokeCommand::Stroke> strokes;
    size_t vertices = 0;
    size_t cut      = 0;
    for (const int side : {4, 32}) {
        const GridRegion region{64 - side, 64 - side, 63, 63};
        strokes.push_back({
            region,
            TerrainStrokeCommand::Patch::cut(terrain, region),
            TerrainStrokeCommand::Patch::cut(terrain, region)
        });
        vertices += static_cast<size_t>(side * side);
        cut += patchBytes(strokes.back().before) + patchBytes(strokes.back().after);
    }
    CHECK(cut >= 2 * vertices * (sizeof(float) + TerrainAsset::WEIGHTS_PER_VERTEX + 1));

    const size_t list = strokes.capacity() * sizeof(TerrainStrokeCommand::Stroke);
    const TerrainStrokeCommand step(resources, handle, std::move(strokes), "Raise");
    CHECK(step.bytes() == sizeof(TerrainStrokeCommand) + list + cut);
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

TEST("a deleted subtree's step holds each of its entities' components, and a group of steps what they hold together") {
    Bench bench;
    openProject();
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    CommandStack& history = desk.state.document.commands;
    const auto deleted = [&](int children) {
        const EntityId root = scene.createEntity();
        scene.add(root, Transform{});
        for (int child = 0; child < children; ++child) {
            const EntityId id = scene.createEntity();
            scene.add(id, Transform{});
            HierarchyOperations::setParent(scene, id, root);
        }
        deleteEntity(scene, desk.state, root);
        const size_t bytes = history.mergeTarget()->bytes();
        history.endGesture();
        return bytes;
    };
    const size_t alone = deleted(0);
    CHECK(deleted(64) - alone >= 64 * (sizeof(EntityId) + sizeof(Transform)));

    CompositeCommand group("Group");
    group.add(std::make_unique<Holding>("first", 1000));
    group.add(std::make_unique<Holding>("second", 24));
    const size_t together = group.bytes();
    CHECK(together >= sizeof(CompositeCommand) + 1024);
    CompositeCommand larger("Group");
    larger.add(std::make_unique<Holding>("first", 5000));
    larger.add(std::make_unique<Holding>("second", 24));
    CHECK(larger.bytes() - together == 4000);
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

TEST("an edit carried to every selected entity is one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    std::vector<EntityId> lamps;
    for (int i = 0; i < 3; ++i) {
        lamps.push_back(scene.createEntity());
        scene.add(lamps.back(), Transform{});
        scene.add(lamps.back(), Light{});
    }
    for (const EntityId lamp : lamps) desk.state.document.selection.add(lamp);

    Light& active    = scene.get<Light>(lamps.back());
    const Light was  = active;
    active.intensity = 7.0f;
    SharedParts row;
    row.given.set(RowsDetail::firstPart<Light, &Light::intensity>());
    const ComponentEdit<Light> edit{scene, desk.resources(), lamps.back(), was, active, "Edit Light"};
    desk.state.document.commands.push(editSelectionStep(edit, desk.state.document.selection.entities(), row));

    for (const EntityId lamp : lamps) CHECK(scene.get<Light>(lamp).intensity == 7.0f);
    CHECK(desk.state.document.commands.undoDepth() == 1);
    undo(desk.ec);
    for (const EntityId lamp : lamps) CHECK(scene.get<Light>(lamp).intensity == was.intensity);
}

TEST("a scale dragged in the Transform card carries into every selected box's collider, one step for all") {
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

TEST("a deleted entity undone comes back under its id, and the steps before the delete find it again") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    moveTo(desk, cube, 2.0f);
    deleteEntity(scene, desk.state, cube);
    desk.state.document.commands.endGesture();

    undo(desk.ec);
    REQUIRE(scene.isAlive(cube));
    CHECK(scene.get<Transform>(cube).position.x == 2.0f);
    undo(desk.ec);
    CHECK(scene.get<Transform>(cube).position.x != 2.0f);
    undo(desk.ec);
    CHECK(!scene.isAlive(cube));
    redo(desk.ec);
    CHECK(scene.isAlive(cube));
}

TEST("an undone delete in play brings back every component the entity carried, a game's own among them") {
    // A component of the game's own, which the scene format has no row for.
    struct Tally {
        int count = 0;
    };
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    desk.startPlay();
    scene.add(cube, Tally{7});
    deleteEntity(scene, desk.state, cube);
    desk.state.document.commands.endGesture();

    undo(desk.ec);
    REQUIRE(scene.isAlive(cube));
    REQUIRE(scene.has<Tally>(cube));
    CHECK(scene.get<Tally>(cube).count == 7);
    CHECK(scene.has<Mesh>(cube));
}

TEST("an undone delete rewrites nothing that names the entity: a Joint holding it holds the same id") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const Hinge hinge = makeHinge(desk);
    // A second joint names the door too. The door comes back with the same id, so undoing its delete does not touch that joint.
    const EntityId post = createEntity(desk.ec, EntityKind::Cube);
    Joint second;
    second.connected = hinge.door;
    addComponent(desk.ec, {post}, second, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();
    scene.get<Joint>(post).resolvedDistance = 2.5f;

    deleteEntity(scene, desk.state, hinge.door);
    desk.state.document.commands.endGesture();
    undo(desk.ec);

    CHECK(joined(scene, hinge));
    CHECK(scene.get<Joint>(post).connected == hinge.door);
    CHECK(scene.get<Joint>(post).resolvedDistance == 2.5f);
}

TEST("a group of entities under different parents undone puts each back under its own") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const auto place = [&](float x, EntityId parent) {
        const EntityId id = scene.createEntity();
        Transform pose;
        pose.position.x = x;
        scene.add(id, pose);
        if (parent) HierarchyOperations::setParent(scene, id, parent);
        return id;
    };
    const EntityId left  = place(-10.0f, {});
    const EntityId right = place(10.0f, {});
    const EntityId a     = place(1.0f, left);
    const EntityId b     = place(2.0f, right);

    desk.state.document.selection.select(a);
    desk.state.document.selection.add(b);
    groupSelection(scene, desk.state);
    desk.state.document.commands.endGesture();
    undo(desk.ec);

    CHECK(scene.get<Hierarchy>(a).parent() == left);
    CHECK(scene.get<Hierarchy>(b).parent() == right);
    CHECK(scene.get<Transform>(a).position.x == 1.0f);
    CHECK(scene.get<Transform>(b).position.x == 2.0f);
}

TEST("what is reordered, grouped, pasted, duplicated or unparented keeps its place, its turn and its size, scaled to zero itself or by its parent") {
    for (const bool itself : {true, false}) {
        Bench bench;
        Desk& desk = bench.desk;
        openProject();
        Scene& scene = desk.scene();
        const auto place = [&](const Transform& pose, EntityId parent) {
            const EntityId id = scene.createEntity();
            scene.add(id, pose);
            if (parent) HierarchyOperations::setParent(scene, id, parent);
            return id;
        };
        Transform above;
        above.position = {4.0f, 0.0f, 0.0f};
        above.rotation = glm::angleAxis(0.7f, glm::normalize(glm::vec3(1.0f, 2.0f, 0.5f)));
        above.scale    = glm::vec3(itself ? 1.0f : 0.0f);
        Transform whole;
        whole.position = {1.0f, 2.0f, 3.0f};
        whole.rotation = glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
        whole.scale    = {1.0f, 2.0f, 1.0f};
        Transform own = whole;
        if (itself) own.scale = glm::vec3(0.0f);
        const EntityId parent = place(above, {});
        std::vector<EntityId> same = {place(own, parent), place(own, parent), place(own, parent)};

        reparent(desk.ec, {same[1]}, {parent, same[0]}, "Reorder");
        desk.state.document.selection.select(same[0]);
        desk.state.document.selection.add(same[1]);
        groupSelection(scene, desk.state);
        CHECK(HierarchyOperations::parentOf(scene, desk.state.document.selection.active()) == parent);
        desk.state.document.selection.select(same[1]);
        copySelection(desk.ec);
        paste(desk.ec);
        same.push_back(desk.state.document.selection.active());
        desk.state.document.selection.select(same[2]);
        duplicateSelection(desk.ec);
        const EntityId beside = desk.state.document.selection.active();
        reparent(desk.ec, {same[2]}, {}, "Unparent");

        // Seen once everything has a size.
        scene.get<Transform>(parent).scale = glm::vec3(1.0f);
        const glm::mat4 under  = HierarchyOperations::computeWorldMatrix(scene, parent);
        const glm::mat4 stands = under * Transform::computeModelMatrix(whole);
        for (const EntityId id : same) {
            glm::vec3& scale = scene.get<Transform>(id).scale;
            CHECK_NEAR(scale, own.scale, 1e-4f);
            scale = whole.scale;
            const glm::mat4 now = HierarchyOperations::computeWorldMatrix(scene, id);
            for (int axis = 0; axis < 4; ++axis) CHECK_NEAR(glm::vec3(now[axis]), glm::vec3(stands[axis]), 1e-4f);
        }
        // A duplicate goes beside what it copies, along the world's X.
        const glm::vec3 across(HierarchyOperations::computeWorldMatrix(scene, beside)[3] - stands[3]);
        CHECK(across.x > 0.0f);
        CHECK_NEAR(across, glm::vec3(across.x, 0.0f, 0.0f), 1e-4f);
    }
}

TEST("a deleted entity undone after Stop is named again by what held it") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const Hinge hinge = makeHinge(desk);
    UISlider slider;
    slider.knob = hinge.door;
    addComponent(desk.ec, {hinge.frame}, slider, "UISlider", "Add Slider");
    deleteEntity(scene, desk.state, hinge.door);
    desk.state.document.commands.endGesture();

    desk.startPlay();
    desk.stop();
    undo(desk.ec);
    CHECK(joined(scene, hinge));
    CHECK(scene.get<UISlider>(hinge.frame).knob == hinge.door);
}

TEST("a joint and its other body deleted together come back joined, whichever the Hierarchy lists first") {
    for (const bool doorFirst : {true, false}) {
        Bench bench;
        Desk& desk = bench.desk;
        openProject();
        Scene& scene = desk.scene();
        const Hinge hinge = makeHinge(desk);
        const EntityId wall = scene.createEntity();
        HierarchyOperations::setParent(scene, doorFirst ? hinge.door : hinge.frame, wall);
        HierarchyOperations::setParent(scene, doorFirst ? hinge.frame : hinge.door, wall);

        desk.state.document.selection.select(hinge.door);
        desk.state.document.selection.add(hinge.frame);
        deleteSelection(scene, desk.state);
        desk.state.document.commands.endGesture();
        for (int time = 0; time < 2; ++time) {
            undo(desk.ec);
            CHECK(joined(scene, hinge));
            redo(desk.ec);
        }
    }
}

TEST("a joint and its other body deleted one after the other come back joined, in either order") {
    for (const bool doorFirst : {true, false}) {
        Bench bench;
        Desk& desk = bench.desk;
        openProject();
        Scene& scene = desk.scene();
        const Hinge hinge = makeHinge(desk);

        deleteEntity(scene, desk.state, doorFirst ? hinge.door : hinge.frame);
        desk.state.document.commands.endGesture();
        deleteEntity(scene, desk.state, doorFirst ? hinge.frame : hinge.door);
        desk.state.document.commands.endGesture();
        for (int time = 0; time < 2; ++time) {
            undo(desk.ec);
            undo(desk.ec);
            CHECK(joined(scene, hinge));
            redo(desk.ec);
            redo(desk.ec);
        }
    }
}

TEST("a Joint an undo or redo writes back holds its other body as it came back since the step was made") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const Hinge hinge = makeHinge(desk);
    connect(desk, hinge, {});
    connect(desk, hinge, hinge.door);
    bringBackDoor(desk, hinge);

    undo(desk.ec);
    redo(desk.ec);
    CHECK(joined(scene, hinge));
    undo(desk.ec);
    undo(desk.ec);
    CHECK(joined(scene, hinge));
    undo(desk.ec);
    redo(desk.ec);
    CHECK(joined(scene, hinge));

    const Joint removed = scene.get<Joint>(hinge.frame);
    scene.remove<Joint>(hinge.frame);
    desk.state.document.commands.push(
        std::make_unique<RemoveComponentCommand<Joint>>(hinge.frame, removed, "Remove")
    );
    desk.state.document.commands.endGesture();
    bringBackDoor(desk, hinge);
    undo(desk.ec);
    CHECK(joined(scene, hinge));
}

TEST("a Joint set to an entity just made, both undone and both redone, holds it again") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId frame = createEntity(desk.ec, EntityKind::Cube);
    addComponent(desk.ec, {frame}, Joint{}, "Joint", "Add Joint");
    desk.state.document.commands.endGesture();
    const Hinge hinge{createEntity(desk.ec, EntityKind::Cube), frame};
    desk.state.document.commands.endGesture();
    connect(desk, hinge, hinge.door);

    undo(desk.ec);
    undo(desk.ec);
    REQUIRE(!scene.isAlive(hinge.door));
    redo(desk.ec);
    redo(desk.ec);
    CHECK(joined(scene, hinge));
}

TEST("in a world the game loads in play, an undone delete brings back the id that world gave it") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::string level = (openProject() / "level.json").string();
    Scene& scene = desk.scene();
    const Hinge hinge = makeHinge(desk);
    REQUIRE(SceneSerializer::save(scene, desk.resources(), level));

    // The entities of a level read in play get the same slots, but their ids are numbered afresh.
    desk.startPlay();
    FrameContext& ctx = desk.ec.frame;
    ctx.sceneChange.load(level, scene.epoch());
    ctx.sceneChange.update(ctx);
    const Hinge read{scene.liveAt(hinge.door.slot()), scene.liveAt(hinge.frame.slot())};
    REQUIRE(joined(scene, read));
    deleteEntity(scene, desk.state, read.door);
    desk.state.document.commands.endGesture();
    undo(desk.ec);
    CHECK(joined(scene, read));
}

TEST("an entity deleted in play comes back by undo, whatever the game made since") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const Hinge hinge = makeHinge(desk);
    desk.startPlay();
    deleteEntity(scene, desk.state, hinge.door);
    desk.state.document.commands.endGesture();
    scene.createEntity();
    undo(desk.ec);
    CHECK(joined(scene, hinge));
}

TEST("a step made before Play writes, after Stop, the entity it named, under the id it had") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    // The door takes a slot that was used before, so its id is past the slot's first generation.
    scene.destroyEntity(scene.createEntity());
    const Hinge hinge = makeHinge(desk);
    REQUIRE(hinge.door.generation() > 0);
    connect(desk, hinge, {});
    connect(desk, hinge, hinge.door);

    desk.startPlay();
    desk.stop();
    undo(desk.ec);
    redo(desk.ec);
    CHECK(scene.isAlive(hinge.door));
    CHECK(scene.get<Joint>(hinge.frame).connected == hinge.door);
}

TEST("an entity brought back before Play, and again in play, is the same entity after Stop") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const Hinge hinge = makeHinge(desk);
    connect(desk, hinge, {});
    connect(desk, hinge, hinge.door);
    bringBackDoor(desk, hinge);

    desk.startPlay();
    bringBackDoor(desk, hinge);
    desk.stop();

    undo(desk.ec);
    redo(desk.ec);
    CHECK(joined(scene, hinge));
}

TEST("an edit made through a scope settles what it leaves, as a card's does: a body edited wakes") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube);
    addComponent(desk.ec, {crate}, Rigidbody{}, "Rigidbody", "Add Rigidbody");
    scene.get<Rigidbody>(crate).sleeping = true;
    {
        EditScope<Rigidbody> body(desk.ec, crate, "Edit Rigidbody");
        body->mass = 5.0f;
    }
    CHECK(!scene.get<Rigidbody>(crate).sleeping);
}

#include "actions/component_actions.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ecs/component/animation/animator.h"
#include "ecs/component/render/camera.h"
#include "undo/component_commands.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"
#include "undo/entity_commands.h"
#include "undo/entity_snapshot.h"
#include "editor_state.h"
#include "undo/prefab_overrides.h"
#include "ecs/scene.h"
#include "resource/resource_manager.h"
#include "session/play_session.h"
#include "system/animation/animation_system.h"
#include "system/script/behaviors.h"

namespace Vkm::Engine::EditorActions {

namespace {

using ScriptState = std::optional<ScriptComponent>;  ///< Empty when the entity has no ScriptComponent.

void pushScriptStep(EditorCoreContext& ec, EntityId id, ScriptState before, const char* label) {
    Scene& scene = ec.frame.scene;
    const ScriptComponent& script = scene.get<ScriptComponent>(id);
    if (script.behaviors.empty() && script.unknown.empty()) scene.remove<ScriptComponent>(id);
    ScriptState after = ScriptEditCommand::capture(scene, id);
    auto step = std::make_unique<ScriptEditCommand>(id, std::move(before), std::move(after), label);
    ec.state.document.commands.push(std::move(step));
}

template <typename Change>
void replaceSubtree(EditorCoreContext& ec, EntityId id, const char* label, Change&& change) {
    Scene& scene = ec.frame.scene;
    SubtreeSnapshot before = SubtreeSnapshot::capture(scene, id);
    change(scene);
    SubtreeSnapshot after = SubtreeSnapshot::capture(scene, id);
    auto step = std::make_unique<SubtreeReplaceCommand>(std::move(before), std::move(after), label);
    ec.state.document.commands.push(std::move(step));
}

} // namespace

void addBehavior(EditorCoreContext& ec, EntityId id, const std::string& type) {
    std::unique_ptr<BehaviorBase> behavior = BehaviorRegistry::create(type);
    if (!behavior) return;

    Scene& scene = ec.frame.scene;
    EditorState& state = ec.state;

    const bool had = scene.has<ScriptComponent>(id);
    std::optional<ScriptComponent> before = ScriptEditCommand::capture(scene, id);
    scene.getOrAdd<ScriptComponent>(id).behaviors.push_back(std::move(behavior));
    std::optional<ScriptComponent> after = ScriptEditCommand::capture(scene, id);
    state.document.commands.push(
        std::make_unique<ScriptEditCommand>(id, std::move(before), std::move(after), "Add Behavior")
    );
    if (!had) {
        PrefabOverrides::warnComponentIsPrefabs(scene, state, id, "Script", "is not stored in the scene");
    }
}

void replaceBehavior(
    EditorCoreContext& ec,
    EntityId id,
    size_t index,
    std::unique_ptr<BehaviorBase> behavior,
    const char* label
) {
    Scene& scene = ec.frame.scene;
    ScriptState before = ScriptEditCommand::capture(scene, id);
    ScriptComponent& script = scene.get<ScriptComponent>(id);
    if (index >= script.behaviors.size()) return;
    if (!behavior) {
        const char* type = script.behaviors[index]->typeName();
        PrefabOverrides::warnComponentIsPrefabs(scene, ec.state, id, type, BACK_FROM_PREFAB);
        removeBehavior(script, index);
    } else {
        script.behaviors[index] = std::move(behavior);
    }
    pushScriptStep(ec, id, std::move(before), label);
}

void removeMissingBehavior(EditorCoreContext& ec, EntityId id, size_t index) {
    Scene& scene = ec.frame.scene;
    ScriptState before = ScriptEditCommand::capture(scene, id);
    ScriptComponent& script = scene.get<ScriptComponent>(id);
    if (index >= script.unknown.size()) return;
    const char* type = script.unknown[index].type.c_str();
    PrefabOverrides::warnComponentIsPrefabs(scene, ec.state, id, type, BACK_FROM_PREFAB);
    script.unknown.erase(script.unknown.begin() + static_cast<std::ptrdiff_t>(index));
    pushScriptStep(ec, id, std::move(before), "Remove Missing Behavior");
}

void buildRagdoll(EditorCoreContext& ec, EntityId id, EntityId rig, const RagdollSettings& settings) {
    const SkeletonAsset& skeleton = ec.frame.resources.get(ec.world().get<Animator>(rig).skeleton);
    replaceSubtree(ec, id, "Build ragdoll", [&](Scene& scene) {
        Vkm::Engine::buildRagdoll(scene, id, skeleton, settings);
    });
}

void clearRagdoll(EditorCoreContext& ec, EntityId id) {
    replaceSubtree(ec, id, "Clear ragdoll", [&](Scene& scene) { Vkm::Engine::clearRagdoll(scene, id); });
}

void poseAtPlayhead(EditorCoreContext& ec, EntityId id, const char* label) {
    Scene& scene = ec.frame.scene;
    const Animation& anim = scene.get<Animation>(id);
    Transform& pose = scene.get<Transform>(id);
    const Transform was = pose;
    AnimationSystem::poseAt(anim, anim.time, pose);
    const bool playing = ec.play.isPlaying();
    if (auto step = poseStep({scene, ec.frame.resources, id, was, pose, label}, playing)) {
        ec.state.document.commands.push(std::move(step));
    }
}

void editAnimation(EditorCoreContext& ec, EntityId id, const AnimationEdit& edit, const char* label) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    Animation& anim = scene.get<Animation>(id);
    Transform& pose = scene.get<Transform>(id);
    const Animation was = anim;
    const Transform from = pose;
    if (edit.keyed) {
        anim = edit.anim;
    } else {
        anim.time    = edit.anim.time;
        anim.playing = edit.anim.playing;
    }
    pose = edit.pose;
    // One composite, because CommandStack::push merges only into the top step.
    auto step = std::make_unique<CompositeCommand>(label);
    if (edit.keyed) step->add(editStep<Animation>({scene, resources, id, was, anim, label}));
    if (auto posed = poseStep({scene, resources, id, from, pose, label}, ec.play.isPlaying())) {
        step->add(std::move(posed));
    }
    if (!step->empty()) ec.state.document.commands.push(std::move(step));
}

void makeMainCamera(EditorCoreContext& ec, EntityId target) {
    Scene& scene = ec.frame.scene;
    // Collected first, because an override step writes to the scene, which must not happen during forEach.
    std::vector<EntityId> moving;
    scene.forEach<Camera>([&](EntityId id, const Camera& c) {
        if (c.active != (id == target)) moving.push_back(id);
    });
    if (moving.empty()) return;

    auto step = std::make_unique<CompositeCommand>("Set Main Camera");
    for (const EntityId id : moving) {
        Camera& camera = scene.get<Camera>(id);
        const Camera before = camera;
        camera.active = id == target;
        step->add(editStep<Camera>({scene, ec.frame.resources, id, before, camera, "Set Main Camera"}));
    }
    ec.state.document.commands.push(std::move(step));
}

} // namespace Vkm::Engine::EditorActions

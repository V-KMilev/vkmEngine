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
#include "system/physics/authoring/ragdoll_build.h"
#include "system/script/behaviors.h"
#include "undo/script_edit_command.h"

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

void addBehavior(EditorCoreContext& ec, const std::vector<EntityId>& entities, const std::string& type) {
    constexpr const char* LABEL = "Add Behavior";
    Scene& scene = ec.frame.scene;
    auto step = std::make_unique<CompositeCommand>(LABEL);
    for (const EntityId id : entities) {
        std::unique_ptr<BehaviorBase> behavior = BehaviorRegistry::create(type);
        if (!behavior || !scene.isAlive(id)) continue;
        const bool had     = scene.has<ScriptComponent>(id);
        ScriptState before = ScriptEditCommand::capture(scene, id);
        scene.getOrAdd<ScriptComponent>(id).behaviors.push_back(std::move(behavior));
        ScriptState after = ScriptEditCommand::capture(scene, id);
        step->add(std::make_unique<ScriptEditCommand>(id, std::move(before), std::move(after), LABEL));
        if (had) continue;
        PrefabOverrides::warnComponentIsPrefabs(scene, ec.state, id, "Script", "is not stored in the scene");
    }
    if (!step->empty()) ec.state.document.commands.push(std::move(step));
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

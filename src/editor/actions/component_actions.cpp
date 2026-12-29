#include "actions/component_actions.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ecs/component/animation/animator.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/render/camera.h"
#include "undo/component_commands.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"
#include "undo/entity_commands.h"
#include "undo/entity_snapshot.h"
#include "editor_state.h"
#include "undo/prefab_overrides.h"
#include "ecs/prefab_instances.h"
#include "ecs/scene.h"
#include "io/scene/prefab.h"
#include "resource/resource_manager.h"
#include "system/physics/authoring/ragdoll_build.h"
#include "system/script/behaviors.h"
#include "undo/script_edit_command.h"

namespace Vkm::Engine::EditorActions {

namespace {

using ScriptState = std::optional<ScriptComponent>;  ///< Empty when the entity has no ScriptComponent.

void pushScriptStep(EditorCoreContext& ec, EntityId id, const ScriptComponent& before, const char* label) {
    Scene& scene = ec.frame.scene;
    CommandStack& history = ec.state.document.commands;
    const ScriptComponent& script = scene.get<ScriptComponent>(id);
    if (!script.behaviors.empty() || !script.unknown.empty()) {
        history.push(editStep(ComponentEdit<ScriptComponent>{scene, ec.frame.resources, id, before, script, label}));
        return;
    }
    scene.remove<ScriptComponent>(id);
    history.push(std::make_unique<ScriptEditCommand>(id, before, std::nullopt, label));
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
        ScriptState before = ScriptEditCommand::capture(scene, id);
        scene.getOrAdd<ScriptComponent>(id).behaviors.push_back(std::move(behavior));
        ScriptState after = ScriptEditCommand::capture(scene, id);
        step->add(std::make_unique<ScriptEditCommand>(id, std::move(before), std::move(after), LABEL));
        PrefabOverrides::warnComponentIsPrefabs(scene, ec.state, id, type.c_str(), NOT_IN_SCENE);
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
    ScriptComponent& script = scene.get<ScriptComponent>(id);
    if (index >= script.behaviors.size()) return;
    const ScriptComponent before = script;
    if (!behavior) {
        const char* type = script.behaviors[index]->typeName();
        PrefabOverrides::warnComponentIsPrefabs(scene, ec.state, id, type, BACK_FROM_PREFAB);
        removeBehavior(script, index);
    } else {
        script.behaviors[index] = std::move(behavior);
    }
    pushScriptStep(ec, id, before, label);
}

void removeMissingBehavior(EditorCoreContext& ec, EntityId id, size_t index) {
    Scene& scene = ec.frame.scene;
    ScriptComponent& script = scene.get<ScriptComponent>(id);
    if (index >= script.unknown.size()) return;
    const ScriptComponent before = script;
    const char* type = script.unknown[index].type.c_str();
    PrefabOverrides::warnComponentIsPrefabs(scene, ec.state, id, type, BACK_FROM_PREFAB);
    script.unknown.erase(script.unknown.begin() + static_cast<std::ptrdiff_t>(index));
    pushScriptStep(ec, id, before, "Remove Missing Behavior");
}

void buildRagdoll(EditorCoreContext& ec, EntityId id, EntityId rig, const RagdollSettings& settings) {
    const SkeletonAsset& skeleton = ec.frame.resources.get(ec.world().get<Animator>(rig).skeleton);
    replaceSubtree(ec, id, "Build ragdoll", [&](Scene& scene) {
        Vkm::Engine::buildRagdoll(scene, id, skeleton, settings);
        const Ragdoll* built = scene.tryGet<Ragdoll>(id);
        // The scene would store the bones, but not the component on a prefab's entity that they belong to.
        if (built && Prefab::isPrefabOwned(scene, id)) Prefab::adopt(scene, built->root);
    });
    PrefabOverrides::warnComponentIsPrefabs(ec.frame.scene, ec.state, id, "Ragdoll", NOT_IN_SCENE);
}

void clearRagdoll(EditorCoreContext& ec, EntityId id) {
    replaceSubtree(ec, id, "Clear ragdoll", [&](Scene& scene) { Vkm::Engine::clearRagdoll(scene, id); });
    PrefabOverrides::warnComponentIsPrefabs(ec.frame.scene, ec.state, id, "Ragdoll", BACK_FROM_PREFAB);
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

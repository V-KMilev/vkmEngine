#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "core/frame_context.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"
#include "editor_core_context.h"

#include "undo/component_commands.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"
#include "undo/prefab_overrides.h"
#include "editor_state.h"

namespace Vkm::Engine {

class BehaviorBase;
struct RagdollSettings;

namespace EditorActions {

inline constexpr const char* NOT_IN_SCENE     = "is not stored in the scene";                ///< The end of the warning for a component or a behavior that is added to a prefab instance.
inline constexpr const char* BACK_FROM_PREFAB = "comes back from the prefab on the next load";  ///< And for one that is removed from it.

/**
 * @brief Add @p component to each entity that has no T, as one undo step.
 *
 * Warns on an instance's root and on its parts, because the scene does not save it there.
 *
 * @tparam T A component of VKM_SCENE_COMPONENTS other than ScriptComponent.
 * @param ec        The frame.
 * @param entities  The entities to add to.
 * @param component The value to add.
 * @param title     The component's name, for the warning.
 * @param label     The text of the history entry. The command keeps the pointer.
 */
template<typename T>
void addComponent(
    EditorCoreContext& ec,
    const std::vector<EntityId>& entities,
    const T& component,
    const char* title,
    const char* label
) {
    Scene& scene = ec.frame.scene;
    auto step    = std::make_unique<CompositeCommand>(label);
    for (const EntityId id : entities) {
        if (!scene.isAlive(id) || scene.has<T>(id)) continue;
        step->add(std::make_unique<AddComponentCommand<T>>(id, scene.add(id, component), label));
        PrefabOverrides::warnComponentIsPrefabs(scene, ec.state, id, title, NOT_IN_SCENE);
    }
    if (!step->empty()) ec.state.document.commands.push(std::move(step));
}

/**
 * @brief Remove the T of each entity that has one, as one undo step.
 *
 * Warns when the prefab will bring it back.
 *
 * @tparam T A component of VKM_SCENE_COMPONENTS other than ScriptComponent.
 * @param ec       The frame.
 * @param entities The entities to take it from.
 * @param title    The component's name, for the warning.
 * @param label    The text of the history entry. The command keeps the pointer.
 */
template<typename T>
void removeComponent(
    EditorCoreContext& ec,
    const std::vector<EntityId>& entities,
    const char* title,
    const char* label
) {
    Scene& scene = ec.frame.scene;
    auto step    = std::make_unique<CompositeCommand>(label);
    for (const EntityId id : entities) {
        if (!scene.isAlive(id) || !scene.has<T>(id)) continue;
        step->add(std::make_unique<RemoveComponentCommand<T>>(id, scene.get<T>(id), label));
        scene.remove<T>(id);
        PrefabOverrides::warnComponentIsPrefabs(scene, ec.state, id, title, BACK_FROM_PREFAB);
    }
    if (!step->empty()) ec.state.document.commands.push(std::move(step));
}

/**
 * @brief Give the saved fields of @p source to the T of one entity.
 *
 * @tparam T A reflected component of VKM_SCENE_COMPONENTS other than ScriptComponent.
 * @param ec     The frame.
 * @param entity It must have a T.
 * @param source The values to give.
 * @param label  The text of the history entry. The command keeps the pointer.
 * @return The undo step, for the caller to push.
 */
template<typename T>
std::unique_ptr<Command> giveValues(EditorCoreContext& ec, EntityId entity, const T& source, const char* label) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    T& value = scene.get<T>(entity);
    const T was = value;
    value = withAuthored(value, source);
    settleEdit(value, resources);
    const ComponentEdit<T> edit{scene, resources, entity, was, value, label};
    if constexpr (std::is_same_v<T, Transform>) return transformStep(edit);
    else                                        return editStep(edit);
}

/**
 * @brief Give the saved fields of @p source to every selected entity that has a T, as one undo step.
 *
 * @tparam T A reflected component of VKM_SCENE_COMPONENTS other than ScriptComponent.
 * @param ec     The frame.
 * @param source The values to give.
 * @param label  The text of the history entry. The command keeps the pointer.
 */
template<typename T>
void pasteValues(EditorCoreContext& ec, const T& source, const char* label) {
    const Scene& scene = ec.frame.scene;
    auto step = std::make_unique<CompositeCommand>(label);
    for (const EntityId target : ec.state.document.selection.entities()) {
        if (scene.isAlive(target) && scene.has<T>(target)) step->add(giveValues(ec, target, source, label));
    }
    if (!step->empty()) ec.state.document.commands.push(std::move(step));
}

/**
 * @brief Set one of the scene's own values as one undo step, which merges while its gesture is open.
 *
 * @tparam S Environment or PhysicsSettings.
 * @param ec    The frame.
 * @param value The new value.
 * @param label The text of the history entry. The command keeps the pointer.
 */
template<typename S>
void setSceneValue(EditorCoreContext& ec, const S& value, const char* label) {
    Scene& scene = ec.frame.scene;
    auto step    = std::make_unique<SceneValueEditCommand<S>>(sceneValue<S>(scene), value, label);
    step->redo(scene, ec.state);
    ec.state.document.commands.push(std::move(step));
}

/**
 * @brief Add a behavior to each entity as one undo step, with a ScriptComponent for one that has none.
 *
 * @param ec       The frame.
 * @param entities The entities to add to.
 * @param type     A registered behavior type.
 */
void addBehavior(EditorCoreContext& ec, const std::vector<EntityId>& entities, const std::string& type);

/**
 * @brief Replace or remove a behavior as one undo step.
 *
 * Removing the last one removes the ScriptComponent too.
 *
 * @param ec       The frame.
 * @param id       An entity with a ScriptComponent.
 * @param index    Into ScriptComponent::behaviors.
 * @param behavior The new behavior, or null to remove the old one.
 * @param label    The text of the history entry. The command keeps the pointer.
 */
void replaceBehavior(
    EditorCoreContext& ec,
    EntityId id,
    size_t index,
    std::unique_ptr<BehaviorBase> behavior,
    const char* label
);

/**
 * @brief Remove a behavior whose type is not registered, as one undo step.
 *
 * @param ec    The frame.
 * @param id    An entity with a ScriptComponent.
 * @param index Into ScriptComponent::unknown.
 */
void removeMissingBehavior(EditorCoreContext& ec, EntityId id, size_t index);

/**
 * @brief Build a ragdoll on @p id as one undo step.
 *
 * @param ec       The frame.
 * @param id       The entity that gets the ragdoll.
 * @param rig      The entity whose Animator names the skeleton.
 * @param settings How thick, heavy and stiff the ragdoll is.
 */
void buildRagdoll(EditorCoreContext& ec, EntityId id, EntityId rig, const RagdollSettings& settings);

/// Remove the ragdoll of @p id and its bones, as one undo step.
void clearRagdoll(EditorCoreContext& ec, EntityId id);

/**
 * @brief Make @p target the only active camera, as one undo step.
 *
 * @param ec     The frame.
 * @param target The camera to make active.
 */
void makeMainCamera(EditorCoreContext& ec, EntityId target);

} // namespace EditorActions

} // namespace Vkm::Engine

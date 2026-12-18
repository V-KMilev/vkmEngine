#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

#include "core/frame_context.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"
#include "editor_core_context.h"
#include "system/physics/authoring/ragdoll_build.h"
#include "system/script/behavior_base.h"

#include "undo/component_commands.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"
#include "undo/prefab_overrides.h"
#include "editor_state.h"

namespace Vkm::Engine {

namespace EditorActions {

/**
 * @brief Add @p component to @p id as one undo step. Warns inside a prefab instance, because the scene does not save it there.
 *
 * @tparam T A component of VKM_SCENE_COMPONENTS other than ScriptComponent.
 * @param ec        The frame.
 * @param id        The entity to add to. It must not have a T.
 * @param component The value to add.
 * @param title     The component's name, for the warning.
 * @param label     The text of the history entry. The command keeps the pointer.
 * @return The component in the scene.
 */
template<typename T>
T& addComponent(EditorCoreContext& ec, EntityId id, T component, const char* title, const char* label) {
    T& stored = ec.frame.scene.add(id, std::move(component));
    ec.state.document.commands.push(std::make_unique<AddComponentCommand<T>>(id, stored, label));
    PrefabOverrides::warnComponentIsPrefabs(
        ec.frame.scene,
        ec.state,
        id,
        title,
        "is not stored in the scene"
    );
    return stored;
}

inline constexpr const char* BACK_FROM_PREFAB = "comes back from the prefab on the next load";  ///< The end of the warning for a part that is removed from a prefab instance.

/**
 * @brief Remove the T of @p id as one undo step. Warns when the prefab will bring it back.
 *
 * @tparam T A component of VKM_SCENE_COMPONENTS other than ScriptComponent.
 * @param ec    The frame.
 * @param id    The entity, which has a T.
 * @param title The component's name, for the warning.
 * @param label The text of the history entry. The command keeps the pointer.
 */
template<typename T>
void removeComponent(EditorCoreContext& ec, EntityId id, const char* title, const char* label) {
    T taken = ec.frame.scene.get<T>(id);
    ec.frame.scene.remove<T>(id);
    ec.state.document.commands.push(std::make_unique<RemoveComponentCommand<T>>(id, std::move(taken), label));
    PrefabOverrides::warnComponentIsPrefabs(ec.frame.scene, ec.state, id, title, BACK_FROM_PREFAB);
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
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    auto step = std::make_unique<CompositeCommand>(label);
    for (const EntityId target : ec.state.document.selection.entities()) {
        if (!scene.isAlive(target) || !scene.has<T>(target)) continue;
        T& value    = scene.get<T>(target);
        const T was = value;
        value = withAuthored(value, source);
        settleEdit(value, resources);
        const ComponentEdit<T> edit{scene, resources, target, was, value, label};
        if constexpr (std::is_same_v<T, Transform>) step->add(transformStep(edit));
        else step->add(editStep(edit));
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
    S& live = sceneValue<S>(ec.frame.scene);
    const S before = live;
    live = value;
    ec.state.document.commands.push(std::make_unique<SceneValueEditCommand<S>>(before, live, label));
}

/**
 * @brief Add a behavior as one undo step, with a ScriptComponent when the entity has none.
 *
 * @param ec   The frame.
 * @param id   The entity to add to.
 * @param type A registered behavior type.
 */
void addBehavior(EditorCoreContext& ec, EntityId id, const std::string& type);

/**
 * @brief Replace or remove a behavior as one undo step. Removing the last one removes the ScriptComponent too.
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
 * @brief Pose the Transform of @p id as its Animation is now. This is one undo step, but none during play.
 *
 * @param ec    The frame.
 * @param id    An entity with an Animation and a Transform.
 * @param label The text of the history entry. The command keeps the pointer.
 */
void poseAtPlayhead(EditorCoreContext& ec, EntityId id, const char* label);

/// What the Animation panel made of an entity in one frame.
struct AnimationEdit {
    Animation anim;
    Transform pose;
    bool      keyed = false;  ///< Whether a saved field of the clip changed, and not only its time or play state.
};

/**
 * @brief Set the Animation and the Transform of @p id, as one undo step. No step records the clip's time or play state.
 *
 * @param ec    The frame.
 * @param id    An entity with an Animation and a Transform.
 * @param edit  The new values.
 * @param label The text of the history entry. The command keeps the pointer.
 */
void editAnimation(EditorCoreContext& ec, EntityId id, const AnimationEdit& edit, const char* label);

/**
 * @brief Make @p target the only active camera, as one undo step.
 *
 * @param ec     The frame.
 * @param target The camera to make active.
 */
void makeMainCamera(EditorCoreContext& ec, EntityId target);

} // namespace EditorActions

} // namespace Vkm::Engine

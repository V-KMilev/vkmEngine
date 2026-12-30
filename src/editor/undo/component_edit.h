#pragma once

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/reflect/reflect.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"
#include "ecs/scene.h"
#include "undo/command.h"
#include "undo/composite_command.h"
#include "undo/component_commands.h"
#include "undo/command_stack.h"
#include "undo/field_parts.h"
#include "undo/prefab_overrides.h"
#include "editor_core_context.h"
#include "editor_state.h"

namespace Vkm::Engine {

class ResourceManager;
struct Collider;
struct Rigidbody;
struct ScriptComponent;

/**
 * @brief Copy the authored fields of @p from, those that the scene file saves, into @p into.
 *
 * What a play session changed stays that of @p into.
 *
 * @param into The component.
 * @param from Gives the authored values.
 * @return The result.
 */
template <typename T>
T withAuthored(T into, const T& from) {
    static_assert(Reflect::IS_REFLECTED<T>, "only a reflected component names its authored fields");
    Reflect::copyFields(into, from);
    return into;
}

/**
 * @brief An edit of one entity's T that was already made.
 *
 * @tparam T The component.
 */
template <typename T>
struct ComponentEdit {
    Scene&           scene;
    ResourceManager& resources;  ///< For the asset names that an override stores.
    EntityId         entity;
    const T&         before;
    const T&         after;
    const char*      label;      ///< The step keeps the pointer.
};

/// An edit of the U of @p entity that joins the step of @p edit, under the same label.
template <typename U, typename T>
ComponentEdit<U> editOf(const ComponentEdit<T>& edit, EntityId entity, const U& before, const U& after) {
    return {edit.scene, edit.resources, entity, before, after, edit.label};
}

/// Make the step for the value of @p edit alone, without the overrides of a prefab instance: a ComponentEditCommand.
template <typename T>
std::unique_ptr<Command> valueStep(const ComponentEdit<T>& edit) {
    return std::make_unique<ComponentEditCommand<T>>(edit.entity, edit.before, edit.after, edit.label);
}

/// As the other valueStep(), with a ScriptEditCommand.
std::unique_ptr<Command> valueStep(const ComponentEdit<ScriptComponent>& edit);

/**
 * @brief Make the undo step for @p edit.
 *
 * Inside a prefab instance it takes the instance's overrides along (PrefabOverrides::record).
 *
 * @return The step, never null.
 */
template <typename T>
std::unique_ptr<Command> editStep(const ComponentEdit<T>& edit) {
    std::unique_ptr<Command> overrides = PrefabOverrides::record(edit);
    if (!overrides) return valueStep(edit);
    auto step = std::make_unique<CompositeCommand>(edit.label);
    step->add(valueStep(edit));
    step->add(std::move(overrides));
    return step;
}

/**
 * @brief Finish an edit on the live component, before its undo step is made.
 *
 * Does nothing for a type without an overload.
 *
 * @param component The edited component.
 * @param resources The assets that it names.
 */
template <typename T>
void settleEdit(T& component, const ResourceManager& resources) {
    (void)component;
    (void)resources;
}

/// Wake the body, so that the edit has an effect on one that is asleep.
void settleEdit(Rigidbody& body, const ResourceManager& resources);

/**
 * @brief Make the undo step for a Transform that the playhead of a clip has posed.
 *
 * @param edit    The Transform before and after the pose.
 * @param playing Whether a play session runs. Its poses are not saved.
 * @return The step, or null when nothing moved or a session is running.
 */
inline std::unique_ptr<Command> poseStep(const ComponentEdit<Transform>& edit, bool playing) {
    const Transform& before = edit.before;
    const Transform& now    = edit.after;
    const bool posed = now.position != before.position || now.rotation != before.rotation
        || now.scale != before.scale;
    if (!posed || playing) return nullptr;
    return editStep(edit);
}

/**
 * @brief Make one undo step for an edit that scaled an entity and the parts of its live Collider.
 *
 * @param edit           The Transform's edit.
 * @param colliderBefore The Collider before it.
 * @return One step for both components.
 */
std::unique_ptr<Command> scaledStep(const ComponentEdit<Transform>& edit, const Collider& colliderBefore);

/**
 * @brief Make the undo step for an edit of a Transform.
 *
 * Physics ignores its scale (collider.h), so a new scale is applied to the parts of the live Collider too.
 *
 * @param edit The Transform's edit.
 * @return The step for both, or only editStep()'s when no Collider was scaled.
 */
std::unique_ptr<Command> transformStep(const ComponentEdit<Transform>& edit);

/// Set @p to to @p from, an array element by element.
template <typename V>
void copyField(V& to, const V& from) {
    if constexpr (std::is_array_v<V>) std::copy(std::begin(from), std::end(from), std::begin(to));
    else to = from;
}

/**
 * @brief Give the T of another entity what an edit shares with it.
 *
 * @param into   The value of the other entity.
 * @param edit   The edit.
 * @param shared What of the edit it gets.
 * @return The result, @p into itself when T is not reflected.
 */
template <typename T>
T withShared(T into, const ComponentEdit<T>& edit, const SharedParts& shared) {
    if constexpr (Reflect::IS_REFLECTED<T>) {
        const auto give = [&](std::size_t part, auto& to, const auto& before, const auto& after) {
            if (shared.given[part]) copyField(to, after);
            if constexpr (std::is_same_v<std::decay_t<decltype(to)>, glm::quat>) {
                const bool turns = shared.turned[part] && after != before;
                if (turns) to = glm::normalize(after * glm::inverse(before) * to);
            }
        };
        forEachPart(0, give, into, edit.before, edit.after);
    }
    return into;
}

/**
 * @brief Apply @p edit to every other selected entity that has a T, and make one undo step for all.
 *
 * @param edit      The edit of one selected entity.
 * @param selection The selected entities, including the edited one.
 * @param shared    What of it the others get. Never a list or a field that names an entity.
 * @return The step for all.
 */
template <typename T>
std::unique_ptr<Command> editSelectionStep(
    const ComponentEdit<T>& edit,
    const std::vector<EntityId>& selection,
    const SharedParts& shared
) {
    const auto stepOf = [](const ComponentEdit<T>& made) {
        if constexpr (std::is_same_v<T, Transform>) return transformStep(made);
        else return editStep(made);
    };
    Scene& scene = edit.scene;
    std::vector<EntityId> others;
    for (const EntityId other : selection) {
        if (other != edit.entity && scene.isAlive(other) && scene.has<T>(other)) others.push_back(other);
    }
    if (others.empty()) return stepOf(edit);

    auto step = std::make_unique<CompositeCommand>(edit.label);
    step->add(stepOf(edit));
    if (!shared.any()) return step;
    for (const EntityId other : others) {
        T& value    = scene.get<T>(other);
        const T was = value;
        value = withShared(value, edit, shared);
        settleEdit(value, edit.resources);
        step->add(stepOf(editOf(edit, other, was, value)));
    }
    return step;
}

/**
 * @brief Write access to a component of one entity.
 *
 * It pushes the undo step when the scope ends.
 *
 *     EditScope<Mesh> mesh(ec, id, "Assign Material");
 *     mesh->material = MaterialHandle{key};
 *
 * A drag opens a scope in each frame, and the steps merge. Do not add or remove a T while a scope is open: that moves the storage it refers to.
 *
 * @tparam T The component, which the entity must have.
 */
template <typename T>
class EditScope {
    public:
        /**
         * @brief Give write access to the T of the entity @p id.
         *
         * @param ec    Gives the world and its assets, and takes the undo step.
         * @param id    The entity.
         * @param label The step keeps the pointer.
         */
        EditScope(EditorCoreContext& ec, EntityId id, const char* label)
            : m_ec(ec)
            , m_id(id)
            , m_label(label)
            , m_live(ec.frame.scene.get<T>(id))
            , m_before(m_live) {}

        ~EditScope() {
            if (m_discarded) return;
            ResourceManager& resources = m_ec.frame.resources;
            settleEdit(m_live, resources);
            const ComponentEdit<T> edit{m_ec.frame.scene, resources, m_id, m_before, m_live, m_label};
            const std::vector<EntityId>& selection = m_ec.state.document.selection.entities();
            m_ec.state.document.commands.push(
                m_carried ? editSelectionStep(edit, selection, m_shared) : editStep(edit)
            );
        }

        EditScope(const EditScope& other) = delete;
        EditScope& operator=(const EditScope& other) = delete;

        EditScope(EditScope && other) = delete;
        EditScope& operator=(EditScope && other) = delete;

    public:
        T* operator->() const noexcept { return &m_live; }
        T& operator*() const noexcept { return m_live; }

        /// Push no step at the end.
        void discard() noexcept { m_discarded = true; }

        /**
         * @brief Apply the edit to every other selected entity that has a T too.
         *
         * @param shared What of it the others get.
         */
        void carryToSelection(const SharedParts& shared) noexcept {
            m_carried = true;
            m_shared  = shared;
        }

    private:
        EditorCoreContext& m_ec;
        EntityId           m_id;
        const char*        m_label;
        T&                 m_live;
        T                  m_before;
        SharedParts        m_shared;  ///< What carryToSelection gives.
        bool               m_discarded = false;
        bool               m_carried   = false;
};

} // namespace Vkm::Engine

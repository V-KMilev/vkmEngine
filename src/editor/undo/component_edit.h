#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/reflect/reflect.h"
#include "core/system.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/entity.h"
#include "ecs/scene.h"
#include "undo/command.h"
#include "undo/composite_command.h"
#include "undo/component_commands.h"
#include "undo/command_stack.h"
#include "undo/prefab_overrides.h"
#include "system/physics/authoring/collider_fit.h"
#include "editor_core_context.h"
#include "editor_state.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief Copy the authored fields of @p from, those that the scene file saves, into @p into. What a play session changed stays that of @p into.
 *
 * @param into The component.
 * @param from Gives the authored values.
 * @return The result.
 */
template <typename T>
T withAuthored(T into, const T& from) {
    static_assert(Reflect::IS_REFLECTED<T>, "only a reflected component names its authored fields");
    constexpr auto fields = Reflect::Traits<T>::fields();
    std::apply([&](const auto&... field) { ((into.*(field.ptr) = from.*(field.ptr)), ...); }, fields);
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
    const char*      label;  ///< The step keeps the pointer.
};

/// An edit of the U of @p entity that joins the step of @p edit, under the same label.
template <typename U, typename T>
ComponentEdit<U> editOf(const ComponentEdit<T>& edit, EntityId entity, const U& before, const U& after) {
    return {edit.scene, edit.resources, entity, before, after, edit.label};
}

/**
 * @brief Make the undo step for @p edit: an override inside a prefab instance (PrefabOverrides::record), else a ComponentEditCommand.
 *
 * @return The step, never null.
 */
template <typename T>
std::unique_ptr<Command> editStep(const ComponentEdit<T>& edit) {
    if (auto step = PrefabOverrides::record(edit)) return step;
    return std::make_unique<ComponentEditCommand<T>>(edit.entity, edit.before, edit.after, edit.label);
}

/// The undo step for a ScriptComponent. It holds all behaviors, because an instance cannot override them one by one.
inline std::unique_ptr<Command> editStep(const ComponentEdit<ScriptComponent>& edit) {
    return std::make_unique<ScriptEditCommand>(edit.entity, edit.before, edit.after, edit.label);
}

/**
 * @brief Finish an edit on the live component, before its undo step is made. Does nothing for a type without an overload.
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
inline void settleEdit(Rigidbody& body, const ResourceManager&) {
    Rigidbody::wake(body);
}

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
inline std::unique_ptr<Command> scaledStep(
    const ComponentEdit<Transform>& edit,
    const Collider& colliderBefore
) {
    const Collider& collider = edit.scene.get<Collider>(edit.entity);
    auto step = std::make_unique<CompositeCommand>(edit.label);
    step->add(editStep(edit));
    step->add(editStep(editOf(edit, edit.entity, colliderBefore, collider)));
    return step;
}

/**
 * @brief Make the undo step for an edit of a Transform. Physics ignores its scale (collider.h), so a new scale is applied to the parts of the live Collider too.
 *
 * @param edit The Transform's edit.
 * @return The step for both, or only editStep()'s when no Collider was scaled.
 */
inline std::unique_ptr<Command> transformStep(const ComponentEdit<Transform>& edit) {
    Collider* collider = edit.scene.tryGet<Collider>(edit.entity);
    if (!collider || edit.after.scale == edit.before.scale) return editStep(edit);
    const Collider was = *collider;
    collider->parts = rescaleParts(was.parts, edit.before.scale, edit.after.scale);
    return scaledStep(edit, was);
}

/// Set @p to to @p from, an array element by element.
template <typename V>
void copyField(V& to, const V& from) {
    if constexpr (std::is_array_v<V>) std::copy(std::begin(from), std::end(from), std::begin(to));
    else to = from;
}

/**
 * @brief Copy the fields of @p from that @p mask names into @p into.
 *
 * @param into Gets the fields.
 * @param from Gives them.
 * @param mask Bit i stands for reflected field i.
 * @return The result, @p into itself when T is not reflected.
 */
template <typename T>
T withFields(T into, const T& from, uint64_t mask) {
    if constexpr (Reflect::IS_REFLECTED<T>) {
        size_t index = 0;
        const auto take = [&](const auto& field) {
            if (mask & (uint64_t{1} << index)) copyField(into.*(field.ptr), from.*(field.ptr));
            ++index;
        };
        std::apply([&](const auto&... field) { (take(field), ...); }, Reflect::Traits<T>::fields());
    }
    return into;
}

/**
 * @brief Apply @p edit to every other selected entity that has a T, and make one undo step for all.
 *
 * @param edit      The edit of one selected entity.
 * @param selection The selected entities, including the edited one.
 * @param shared    The fields that the others get, bit i for reflected field i. Never a list or a field that names an entity.
 * @return The step for all.
 */
template <typename T>
std::unique_ptr<Command> editSelectionStep(
    const ComponentEdit<T>& edit,
    const std::vector<EntityId>& selection,
    uint64_t shared
) {
    Scene& scene = edit.scene;
    std::vector<EntityId> others;
    for (const EntityId other : selection) {
        if (other != edit.entity && scene.isAlive(other) && scene.has<T>(other)) others.push_back(other);
    }
    if (others.empty()) return editStep(edit);

    auto step = std::make_unique<CompositeCommand>(edit.label);
    step->add(editStep(edit));
    if (shared == 0) return step;
    for (const EntityId other : others) {
        T& value    = scene.get<T>(other);
        const T was = value;
        value = withFields(value, edit.after, shared);
        settleEdit(value, edit.resources);
        step->add(editStep(editOf(edit, other, was, value)));
    }
    return step;
}

/**
 * @brief Apply an edit of a Transform to @p other: position and scale only on the axes that changed, and the same turn.
 *
 * @param other  The Transform to change.
 * @param before The edited entity's Transform before.
 * @param after  The edited entity's Transform after.
 * @return The result.
 */
inline Transform withMovedAxes(Transform other, const Transform& before, const Transform& after) {
    for (int axis = 0; axis < 3; ++axis) {
        if (after.position[axis] != before.position[axis]) other.position[axis] = after.position[axis];
        if (after.scale[axis] != before.scale[axis])       other.scale[axis]    = after.scale[axis];
    }
    if (after.rotation != before.rotation) {
        other.rotation = glm::normalize(after.rotation * glm::inverse(before.rotation) * other.rotation);
    }
    return other;
}

/**
 * @brief Apply an edit of a Transform to every other selected entity (withMovedAxes), and make one undo step for all.
 *
 * @param edit      The edit of one selected entity.
 * @param selection The selected entities, including the edited one.
 * @return The step for all.
 */
inline std::unique_ptr<Command> transformSelectionStep(
    const ComponentEdit<Transform>& edit,
    const std::vector<EntityId>& selection
) {
    Scene& scene = edit.scene;
    auto step    = std::make_unique<CompositeCommand>(edit.label);
    for (const EntityId other : selection) {
        if (other == edit.entity || !scene.isAlive(other) || !scene.has<Transform>(other)) continue;
        Transform& moved    = scene.get<Transform>(other);
        const Transform was = moved;
        moved = withMovedAxes(moved, edit.before, edit.after);
        step->add(transformStep(editOf(edit, other, was, moved)));
    }
    if (step->empty()) return transformStep(edit);
    step->add(transformStep(edit));
    return step;
}

/**
 * @brief Write access to a component of one entity. It pushes the undo step when the scope ends.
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
            m_ec.state.document.commands.push(m_carried ? carriedStep(edit) : editStep(edit));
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

        /// Apply the edit to every other selected entity that has a T too. Bit i of @p shared stands for reflected field i. A Transform ignores it and takes the axes that changed.
        void carryToSelection(uint64_t shared) noexcept {
            m_carried = true;
            m_shared  = shared;
        }

    private:
        std::unique_ptr<Command> carriedStep(const ComponentEdit<T>& edit) const {
            const std::vector<EntityId>& selection = m_ec.state.document.selection.entities();
            if constexpr (std::is_same_v<T, Transform>) return transformSelectionStep(edit, selection);
            else return editSelectionStep(edit, selection, m_shared);
        }

    private:
        EditorCoreContext& m_ec;
        EntityId           m_id;
        const char*        m_label;
        T&                 m_live;
        T                  m_before;
        bool               m_discarded = false;
        bool               m_carried   = false;
        uint64_t           m_shared    = 0;
};

} // namespace Vkm::Engine

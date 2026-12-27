#pragma once

#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"
#include "editor_core_context.h"
#include "editor_state.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief What an agent's tools do with one kind of component, by its key in the scene's file.
 *
 * Each change is an undo step. The label is the text of the history entry, and the step keeps the pointer.
 */
struct AgentComponent {
    const char* name;  ///< Its key (sceneKey).

    bool (*isOn)(const Scene& scene, EntityId id);

    /**
     * @brief Give the component of @p id the fields in @p fields, and add it first where it is missing.
     *
     * A number past its range is brought back into it (settleRanges).
     *
     * Null for one that is changed by other means: Hierarchy, Script and Ragdoll.
     *
     * @param fields As the scene's file has them, checked (refuseUnfit), and with entities that are there.
     */
    void (*set)(EditorCoreContext& ec, EntityId id, const nlohmann::json& fields, const char* label);

    /// Take the component off @p id, or null where `set` is and for a Name and a Transform, which stay.
    void (*remove)(EditorCoreContext& ec, EntityId id, const char* label);
};

/// Every component that a scene's file can hold.
const std::vector<AgentComponent>& agentComponents();

/// The component of agentComponents() called @p name, or null.
const AgentComponent* agentComponent(const std::string& name);

/**
 * @brief Bring what an agent changed in @p value into the ranges of its fields, as the Inspector does with an edit, and say so in a toast when a number was past its range.
 *
 * @param was  The value before.
 * @param what The name of the value, for the toast.
 */
template<typename T>
void settleRanges(EditorCoreContext& ec, T& value, const T& was, const std::string& what) {
    const T asked = value;
    Reflect::clampChanges(value, was);
    if (!Reflect::same(asked, value)) ec.state.shell.toasts.push(ToastKind::Warning, what + ": a number past its range was brought back into it");
}

/// The entity whose slot is @p number, or an AgentRefusal when there is none.
EntityId entityNumbered(const Scene& scene, uint32_t number);

} // namespace Vkm::Engine

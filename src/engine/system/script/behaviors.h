#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ecs/entity.h"
#include "ecs/scene.h"
#include "ecs/component/script/script_component.h"
#include "system/script/behavior_base.h"
#include "system/script/behavior_registry.h"

namespace Vkm::Engine {

/**
 * @brief Remove the behavior at @p index from @p sc.
 *
 * The others keep their order, also the unknown ones between them.
 *
 * @param sc    The component to remove it from.
 * @param index Into ScriptComponent::behaviors. Nothing is removed when it is past the end.
 */
inline void removeBehavior(ScriptComponent& sc, size_t index) {
    if (index >= sc.behaviors.size()) return;
    sc.behaviors.erase(sc.behaviors.begin() + static_cast<std::ptrdiff_t>(index));
    for (UnknownBehavior& held : sc.unknown) {
        if (held.constructedBefore > index) --held.constructedBefore;
    }
}

/**
 * @brief Call @p visit for each entity that the behaviors' fields name, a null one and those in a behavior kept as text too.
 *
 * @param script The behaviors of an entity.
 * @param visit  Changes the entity to set the field.
 */
void forEachEntityRef(ScriptComponent& script, const std::function<void(EntityId&)>& visit);

/**
 * @brief Attach a new T to @p entity.
 *
 * Gameplay uses BehaviorBase::addBehavior, which also connects it to the session at once.
 *
 * @tparam T A behavior with a VKM_BEHAVIOR block and a default constructor.
 * @param scene  Holds the entity.
 * @param entity Must be alive. It gets a ScriptComponent if it has none.
 * @return The new behavior.
 */
template<typename T>
T& addBehavior(Scene& scene, EntityId entity) {
    auto instance = std::make_unique<T>();
    T& behavior = *instance;
    ScriptComponent* script = scene.tryGet<ScriptComponent>(entity);
    if (!script) script = &scene.add(entity, ScriptComponent{});
    script->behaviors.push_back(std::move(instance));
    return behavior;
}

} // namespace Vkm::Engine

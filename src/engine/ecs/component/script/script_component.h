#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "ecs/held_json.h"

namespace Vkm::Engine {

class BehaviorBase;

/**
 * @brief A behavior whose type is not registered, kept as text.
 *
 * Saving the scene writes it back unchanged.
 */
struct UnknownBehavior {
    std::string type;
    HeldJson    properties;

    size_t constructedBefore = 0;  ///< How many of the entity's real behaviors come before it in the list, so that a save keeps its place.
};

/**
 * @brief Holds the behaviors of an entity, and owns them.
 *
 * A copy gets new behaviors with the same authored fields, and none of them has started.
 */
struct ScriptComponent {
    ScriptComponent();
    ~ScriptComponent();

    ScriptComponent(const ScriptComponent& other);
    ScriptComponent& operator=(const ScriptComponent& other);

    ScriptComponent(ScriptComponent && other) noexcept;
    ScriptComponent& operator=(ScriptComponent && other) noexcept;

    std::vector<std::unique_ptr<BehaviorBase>> behaviors;

    std::vector<UnknownBehavior> unknown;
};

} // namespace Vkm::Engine

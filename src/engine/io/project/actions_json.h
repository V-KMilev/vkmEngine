#pragma once

#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "input/input_binding.h"

namespace Vkm::Engine {

/**
 * @brief Read actions from JSON, as project.json's `actions` and a player's bindings file have them.
 *
 * A binding is its name, or `{"bind": name, "scale": s}`.
 *
 * @param doc An object, keyed by the actions' names. Anything else gives no actions.
 * @return Ordered by name. A binding that does not read is skipped with a warning, and an action whose bindings all fail is left out.
 */
std::vector<InputAction> actionsFromJson(const nlohmann::json& doc);

/// The actions of actionsFromJson(), without its warnings.
std::vector<InputAction> readableActions(const nlohmann::json& doc);

/// Write @p actions as actionsFromJson() reads them.
nlohmann::json actionsToJson(const std::vector<InputAction>& actions);

} // namespace Vkm::Engine

#define VKM_LOG_CATEGORY "INPUT"

#include "io/project/actions_json.h"

#include <optional>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "io/json/json_number.h"

namespace Vkm::Engine {

namespace {

std::optional<InputBinding> bindingFromJson(const nlohmann::json& entry) {
    const bool scaled = entry.is_object() && entry.contains("bind");
    const nlohmann::json& named = scaled ? entry["bind"] : entry;
    std::optional<InputBinding> binding =
        named.is_string() ? bindingNamed(named.get<std::string>()) : std::nullopt;
    if (!binding || !scaled) return binding;
    const nlohmann::json scale = entry.value("scale", nlohmann::json(1.0f));
    if (!fitsIn<float>(scale)) return std::nullopt;
    binding->scale = scale.get<float>();
    return binding;
}

std::optional<InputAction> actionFromJson(const std::string& name, const nlohmann::json& list) {
    if (!list.is_array()) return std::nullopt;
    InputAction action{name, {}};
    for (const nlohmann::json& entry : list) {
        if (const std::optional<InputBinding> binding = bindingFromJson(entry)) action.bindings.push_back(*binding);
    }
    if (!list.empty() && action.bindings.empty()) return std::nullopt;
    return action;
}

void warnUnread(const std::string& name, const nlohmann::json& list) {
    if (list.is_array()) {
        for (const nlohmann::json& entry : list) {
            if (bindingFromJson(entry)) continue;
            LOG_WARNING(
                "Action '%s' binds %s, which is no key or button; skipped",
                name.c_str(),
                entry.dump().c_str()
            );
        }
    }
    if (actionFromJson(name, list)) return;
    LOG_WARNING("Action '%s' has no binding that can be read; left out", name.c_str());
}

} // namespace

std::vector<InputAction> actionsFromJson(const nlohmann::json& doc) {
    if (doc.is_object()) {
        for (const auto& [name, list] : doc.items()) warnUnread(name, list);
    }
    return readableActions(doc);
}

std::vector<InputAction> readableActions(const nlohmann::json& doc) {
    std::vector<InputAction> actions;
    if (!doc.is_object()) return actions;
    for (const auto& [name, list] : doc.items()) {
        if (std::optional<InputAction> action = actionFromJson(name, list)) actions.push_back(std::move(*action));
    }
    return actions;
}

nlohmann::json actionsToJson(const std::vector<InputAction>& actions) {
    nlohmann::json doc = nlohmann::json::object();
    for (const InputAction& action : actions) {
        nlohmann::json list = nlohmann::json::array();
        for (const InputBinding& binding : action.bindings) {
            if (binding.scale == 1.0f) list.push_back(bindingName(binding));
            else list.push_back({{"bind", bindingName(binding)}, {"scale", binding.scale}});
        }
        doc[action.name] = std::move(list);
    }
    return doc;
}

} // namespace Vkm::Engine

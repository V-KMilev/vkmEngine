#define VKM_LOG_CATEGORY "SCRIPT"

#include "system/script/behavior_registry.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

#include "vkm_log/logger.h"

namespace Vkm::Engine::BehaviorRegistry {

namespace {

std::unordered_map<std::string, Factory>& factories() {
    static std::unordered_map<std::string, Factory> s_factories;
    return s_factories;
}

} // namespace

bool add(std::string name, Factory factory) {
    if (factories().count(name)) {
        LOG_ERROR(
            "Two behaviors are named '%s': a behavior's name is its class's, without its namespace, so rename one",
            name.c_str()
        );
        return false;
    }
    factories().emplace(std::move(name), std::move(factory));
    return true;
}

std::unique_ptr<BehaviorBase> create(const std::string& name) {
    const auto it = factories().find(name);
    if (it != factories().end()) return it->second();

    // No module was loaded, so the fault is not in the scene.
    if (factories().empty()) {
        LOG_INFO("No gameplay module loaded, so behavior '%s' is left unbuilt", name.c_str());
    } else {
        LOG_ERROR("No behavior registered for '%s' (typo? unregistered behavior?)", name.c_str());
    }
    return nullptr;
}

bool contains(const std::string& name) {
    return factories().count(name) != 0;
}

std::vector<std::string> names() {
    std::vector<std::string> out;
    out.reserve(factories().size());
    for (const auto& [name, factory] : factories()) out.push_back(name);
    std::sort(out.begin(), out.end());
    return out;
}

void clear() {
    factories().clear();
}

} // namespace Vkm::Engine::BehaviorRegistry

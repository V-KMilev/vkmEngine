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
    return it != factories().end() ? it->second() : nullptr;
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

#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief A number under a name, such as one of the game's own choices or the volume of a sound bus.
 */
struct NamedValue {
    std::string name;
    float       value = 0.0f;
};

/// The one of @p values named @p name, or null.
inline const NamedValue* findNamed(const std::vector<NamedValue>& values, std::string_view name) {
    const auto found = std::find_if(values.begin(), values.end(), [&](const NamedValue& each) { return each.name == name; });
    return found != values.end() ? &*found : nullptr;
}

/// Set the one of @p values named @p name to @p value, added when there is none.
inline void setNamed(std::vector<NamedValue>& values, std::string_view name, float value) {
    for (NamedValue& each : values) {
        if (each.name != name) continue;
        each.value = value;
        return;
    }
    values.push_back({std::string(name), value});
}

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::NamedValue)
    VKM_F(name)
    VKM_F(value)
VKM_REFLECT_END()

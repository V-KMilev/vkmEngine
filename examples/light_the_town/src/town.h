#pragma once

#include <cstdio>
#include <string>

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/// Sent once when a lamp is lit, as its light starts to fade up.
struct LampLit {
    Engine::EntityId lamp;
};

/// @p seconds as a clock shows them: minutes, then seconds in two places.
inline std::string clockText(float seconds) {
    const int whole = static_cast<int>(seconds);
    char text[16];
    std::snprintf(text, sizeof(text), "%d:%02d", whole / 60, whole % 60);
    return text;
}

} // namespace Town

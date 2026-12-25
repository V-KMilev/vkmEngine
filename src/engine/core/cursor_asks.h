#pragma once

#include <optional>

#include "vkm_platform/window/window.h"

namespace Vkm::Engine {

/// What the game, a menu and the host each ask of the cursor.
struct CursorAsks {
    Platform::CursorMode                game = Platform::CursorMode::Normal;  ///< Set by GameInput::setCursorMode.
    bool                                menu = false;                         ///< A pausing menu shows.
    std::optional<Platform::CursorMode> host;                                 ///< The host's mode, over both others.

    /// The host's mode, else Normal over a menu, else the game's.
    Platform::CursorMode shown() const {
        if (host) return *host;
        return menu ? Platform::CursorMode::Normal : game;
    }
};

} // namespace Vkm::Engine

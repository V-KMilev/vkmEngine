#pragma once

// What a player chose, for the tests.

#include <utility>

#include "core/player_settings.h"

namespace Vkm::Test {

/// Change the player's settings by @p change, as a settings screen does.
template <typename Change>
void choose(Engine::PlayerStore& player, Change&& change) {
    Engine::PlayerSettings chosen = player.settings();
    change(chosen);
    player.set(std::move(chosen));
}

} // namespace Vkm::Test

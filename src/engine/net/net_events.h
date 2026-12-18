#pragma once

#include <cstdint>
#include <vector>

#include "ecs/entity.h"
#include "net/player_id.h"

namespace Vkm::Engine {

/**
 * @brief A message that a player sent with NetSession::sendMessage, on the server or on this end itself when it plays offline. Each is delivered once, in the order its player sent it.
 */
struct PlayerMessageEvent {
    PlayerId             player = NO_PLAYER;  ///< Offline it is this end's own player, or NO_PLAYER when the game seated none.
    EntityId             entity;              ///< The entity that player drives, or none when nobody is seated.
    std::vector<uint8_t> bytes;
};

} // namespace Vkm::Engine

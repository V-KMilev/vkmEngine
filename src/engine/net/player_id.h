#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief The number of a player.
 *
 * It counts from one, and zero means nobody.
 */
using PlayerId = uint16_t;
constexpr PlayerId NO_PLAYER      = 0;
constexpr PlayerId OFFLINE_PLAYER = 1;  ///< This end's own player when it plays offline.

} // namespace Vkm::Engine

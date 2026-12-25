#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief The number of a player.
 *
 * It counts from one, and zero means nobody.
 */
using PlayerId = uint16_t;
constexpr PlayerId NO_PLAYER    = 0;
constexpr PlayerId FIRST_PLAYER = 1;  ///< The first that a server seats, and the one player of a game played offline.

} // namespace Vkm::Engine

#pragma once

#include <cstdint>
#include <vector>

#include "vkm_network/bit_stream.h"

#include "input/input_command.h"

namespace Vkm::Engine {

constexpr uint32_t NET_DRAWN_FRACTION_BITS = 8;  ///< For the fraction of a tick in CommandPreamble::drawnTick.

constexpr uint32_t NET_DRAWN_FRACTION_MAX = (1u << NET_DRAWN_FRACTION_BITS) - 1;  ///< How many parts a tick is divided into.

/**
 * @brief Write every command that the server has not received, or as many of the newest as the packet has room for.
 *
 * So what a lost packet carried is in the next one too.
 *
 * @param out         The packet, made for Network::MAX_PAYLOAD bytes.
 * @param commands    Of consecutive ticks, oldest first.
 * @param heard       The newest command tick the server says it has received; zero for none.
 * @param actionCount At most MAX_INPUT_ACTIONS. This end's own count (NetSession::setGame), never one that a peer sent.
 */
void writeCommands(
    Network::BitWriter& out,
    const std::vector<InputCommand>& commands,
    uint32_t heard,
    uint32_t actionCount
);

/**
 * @brief Read back what writeCommands wrote.
 *
 * @param in          Stream to read from.
 * @param actionCount At most MAX_INPUT_ACTIONS. This end's own count (NetSession::setGame), never one that a peer sent.
 * @param out         Filled with the commands, oldest first.
 * @return False when the packet is malformed.
 */
bool readCommands(Network::BitReader& in, uint32_t actionCount, std::vector<InputCommand>& out);

/**
 * @brief Round a command as the wire does, so that a client runs its tick on what the server will run it on.
 *
 * @param command     As the input gave it.
 * @param actionCount At most MAX_INPUT_ACTIONS.
 * @return What readCommands() gives for it.
 */
InputCommand asSent(const InputCommand& command, uint32_t actionCount);

} // namespace Vkm::Engine

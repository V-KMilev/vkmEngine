#pragma once

#include <algorithm>
#include <cstdint>

#include "vkm_network/bit_stream.h"

namespace Vkm::Engine {

constexpr uint32_t NET_PROTOCOL = 21;  ///< The number of the protocol this build speaks. A client with another one is refused (Network::Refusal::Protocol).

constexpr float NET_SNAPSHOT_RATE = 64.0f;  ///< The most snapshots a server sends to one player in a second.

/**
 * @brief How many snapshots a second a session sends: NET_SNAPSHOT_RATE, or one for each tick when there are fewer ticks than that.
 *
 * @param tickRate The session's ticks a second; zero for none yet.
 * @return Snapshots a second.
 */
constexpr float snapshotRate(uint32_t tickRate) {
    return tickRate > 0 ? std::min(NET_SNAPSHOT_RATE, static_cast<float>(tickRate)) : NET_SNAPSHOT_RATE;
}

constexpr float NET_COMMAND_RATE = 64.0f;  ///< How many command packets a client sends in a second.

constexpr float NET_LOADING_SECONDS = 30.0f;  ///< How long a client may be silent while it loads the server's world.

/**
 * @brief The kind of a payload, which is its first byte.
 *
 * A game cannot add one: its data travels inside a Snapshot or a Command.
 */
enum class NetMessage : uint8_t {
    Snapshot = 1,  ///< Server to client: what differs in the world from what this client last confirmed.
    World    = 2,  ///< Server to client: load this scene.
    Command  = 3,  ///< Client to server: what the player did, and in which ticks.
    Declined = 4,  ///< Server to client: the game has no place for this player in its new world. A goodbye follows, which carries no reason.
    Count
};

/**
 * @brief Why a server does not take a client.
 *
 * It travels as the bytes of the refusal (Network::Refusal::Host).
 */
enum class NetRefusal : uint8_t {
    Full      = 1,  ///< Every seat is taken.
    Mismatch  = 2,  ///< Another version of the game, other replicated types, other input actions or another world.
    Declined  = 3,  ///< The game itself said no.
    TickRate  = 4,  ///< The two ends tick at different rates.
};

/// Write the kind that a payload starts with.
void writeKind(Network::BitWriter& out, NetMessage kind);

/**
 * @brief Read the kind of a payload.
 *
 * @param in   The payload. On return its kind has been read.
 * @param kind Set to the kind, when it is one that this build knows.
 * @return False when the payload is cut short, or when this build does not know its kind.
 */
bool readKind(Network::BitReader& in, NetMessage& kind);

constexpr float NET_MAX_SCALE = 1024.0f;  ///< The largest scale factor the wire carries, positive or negative. netScale() clamps that of a Transform, and isSayable() refuses a NetSpawn past it.

} // namespace Vkm::Engine

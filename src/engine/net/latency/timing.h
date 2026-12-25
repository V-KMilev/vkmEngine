#pragma once

#include <cstdint>

#include "net/wire/protocol.h"

namespace Vkm::Engine {

constexpr float NET_QUEUE_SECONDS = 0.15f;  ///< The most input delay that a player's queue of commands at the server adds, on top of queueLeast(). A design number: more delay, or more commands skipped and replayed on a lossy link.

constexpr float NET_SNAPSHOTS_BEHIND = 2.0f;  ///< How far behind the server's clock a client draws the world, in snapshots: the one to come, and one that is lost.

/// How many commands to keep waiting at the server: the one that the next tick runs, and those of one lost packet.
constexpr float queueLeast(uint32_t tickRate) {
    return 1.0f + static_cast<float>(tickRate) / NET_COMMAND_RATE;
}

/// The most commands that may stay waiting at the server, and the most ticks in a row that run on a repeat.
constexpr uint32_t queueMost(uint32_t tickRate) {
    return static_cast<uint32_t>(queueLeast(tickRate) + NET_QUEUE_SECONDS * static_cast<float>(tickRate)) + 1;
}

/**
 * @brief How many ticks back a session keeps commands, poses and snapshots, so that a lag of @p maxLag seconds is made up for.
 *
 * It adds what the session delays by itself: the queue at the server, the world drawn behind the server's clock, and the wait for the next snapshot.
 *
 * @param tickRate Ticks a second.
 * @param maxLag   The longest round trip to make up for, in seconds.
 * @return In ticks.
 */
constexpr uint32_t historyTicks(uint32_t tickRate, float maxLag) {
    const float seconds = maxLag + (NET_SNAPSHOTS_BEHIND + 1.0f) / snapshotRate(tickRate);
    return queueMost(tickRate) + static_cast<uint32_t>(seconds * static_cast<float>(tickRate)) + 1;
}

} // namespace Vkm::Engine

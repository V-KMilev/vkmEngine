#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ecs/entity.h"
#include "net/latency/timing.h"

namespace Vkm::Engine {

/**
 * @brief The game this end plays (NetSession::setGame) and the world it loaded (NetSession::setWorld), which the other end of a session must have too.
 */
struct NetGame {
    uint32_t tickRate    = 0;     ///< Ticks a second.
    float    maxLag      = 0.0f;  ///< The longest round trip this end makes up for, in seconds. The other end may make up for another.
    uint32_t actionCount = 0;     ///< How many actions each command carries.
    uint64_t actionNames = 0;     ///< InputMap::actionFingerprint().

    uint64_t              world = 0;  ///< The fingerprint of the world this end loaded, zero for none.
    std::string           worldPath;  ///< The scene file it was loaded from, relative to the project. Empty for none.
    std::vector<EntityId> loaded;     ///< The entities of that world as it was loaded, without those each end runs for itself (NetSilence::Local).

    /// How many ticks back this end keeps commands and poses.
    uint32_t history() const { return historyTicks(tickRate, maxLag); }
};

} // namespace Vkm::Engine

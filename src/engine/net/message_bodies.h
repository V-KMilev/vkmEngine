#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "vkm_network/bit_stream.h"

#include "ecs/settings/weather_course.h"
#include "net/wire/protocol.h"

namespace Vkm::Engine {

// What each message of a join carries, and each payload after its kind (writeKind). Every layout is written and read in one place.

/// What a Hello carries: which build, game and world the client has.
struct HelloBody {
    uint32_t schema   = 0;  ///< NetSchema::fingerprint().
    uint64_t game     = 0;  ///< NetGame::fingerprint().
    uint64_t world    = 0;  ///< The fingerprint of the world the client loaded.
    uint16_t tickRate = 0;  ///< Ticks a second.

    /// Write the fields as the bytes of a Hello.
    void write(Network::BitWriter& out) const;

    /**
     * @brief Read what write() wrote.
     *
     * The reader fails when the body is cut short.
     */
    void read(Network::BitReader& in);
};

/// What a refusal carries.
struct RefuseBody {
    NetRefusal reason = NetRefusal::Mismatch;

    /// Write the fields as the bytes of a refusal.
    void write(Network::BitWriter& out) const;

    /**
     * @brief Read what write() wrote.
     *
     * The reader fails when the body is cut short.
     */
    void read(Network::BitReader& in);
};

/// What a Welcome carries: the seat a client was given.
struct WelcomeBody {
    uint16_t player          = 0;      ///< Never NO_PLAYER.
    uint8_t  worldGeneration = 0;      ///< The number of the world the server is in now.
    bool     current         = false;  ///< Whether the client has already loaded that world. If not, a World message follows and names it.

    /// Write the fields as the bytes of a Welcome.
    void write(Network::BitWriter& out) const;

    /**
     * @brief Read what write() wrote.
     *
     * The reader fails when the body is cut short.
     */
    void read(Network::BitReader& in);
};

/// What a World message carries: the scene the server is in, which the client must load.
struct WorldBody {
    uint8_t     generation  = 0;  ///< The number of this world, which the server counts up.
    uint64_t    fingerprint = 0;  ///< Of the scene, so the client can tell that it loaded the same one.
    std::string path;             ///< The scene file, relative to the project.

    /// Write the fields after the kind of a World message.
    void write(Network::BitWriter& out) const;

    /**
     * @brief Read what write() wrote.
     *
     * The reader fails when the body is cut short.
     */
    void read(Network::BitReader& in);
};

/// What a Snapshot starts with, before the changes of the world.
struct SnapshotHeader {
    uint8_t  worldGeneration = 0;  ///< The number of the world it describes.
    uint8_t  driveGeneration = 0;  ///< Counts the entities that the client was given to drive, also where it is given the same one again.
    uint32_t slot            = 0;  ///< Of the entity the client drives, up to SlotAllocator::MAX_CLAIMED_INDEX; zero for none.
    uint32_t ground          = 0;  ///< Of what moves and carries that entity (NetServer::Seat::ground), as high at the most; zero for none.
    uint32_t serverTick      = 0;  ///< The server tick it describes.
    uint32_t confirmedTick   = 0;  ///< The newest client tick the server has run.
    uint32_t heard           = 0;  ///< The newest client tick whose command has arrived, run or not.
    uint32_t lowWater        = 0;  ///< The fewest commands that waited in the client's queue since the last snapshot.

    std::optional<WeatherCourse> weather;  ///< The scene's, until the client has confirmed a snapshot that says it.

    /// Write the fields after the kind of a Snapshot.
    void write(Network::BitWriter& out) const;

    /**
     * @brief Read what write() wrote.
     *
     * The reader fails when the header is cut short.
     *
     * @return False when the weather holds a number that is not finite.
     */
    bool read(Network::BitReader& in);
};

/// What a Command packet starts with, before its commands.
struct CommandPreamble {
    uint8_t worldGeneration = 0;    ///< The number of the world the client has loaded.
    uint8_t driveGeneration = 0;    ///< Of the newest snapshot heard. The commands were made for the entity it names.
    double  drawnTick       = 0.0;  ///< The server tick the client was drawing, with its fraction in parts of NET_DRAWN_FRACTION_MAX.

    /**
     * @brief Write the fields after the kind of a Command.
     *
     * A tick before zero is written as zero.
     */
    void write(Network::BitWriter& out) const;

    /**
     * @brief Read what write() wrote.
     *
     * The reader fails when the preamble is cut short.
     */
    void read(Network::BitReader& in);
};

} // namespace Vkm::Engine

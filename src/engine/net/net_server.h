#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "vkm_network/bit_stream.h"
#include "vkm_network/host.h"

#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"
#include "net/latency/rewind.h"
#include "net/replication/silence.h"
#include "net/replication/snapshot.h"
#include "net/net_events.h"
#include "net/net_session.h"
#include "net/wire/protocol.h"
#include "net/player_id.h"

namespace Vkm::Engine {

class Scene;
class ResourceManager;
struct HelloBody;
struct NetGame;

/**
 * @brief The server's half of a NetSession, for as long as it serves.
 *
 * It seats the players, takes their commands and sends them snapshots.
 */
class NetServer {
    public:
        /**
         * @brief Make a server for @p game.
         *
         * It takes no one until open().
         *
         * @param game       The session's game and world. It must outlive this.
         * @param maxPlayers A join past the last seat is refused.
         * @param spawn      The session's SpawnPlayer. It must outlive this.
         * @param despawn    The session's DespawnPlayer. It must outlive this.
         */
        NetServer(
            const NetGame& game,
            uint32_t maxPlayers,
            const NetSession::SpawnPlayer& spawn,
            const NetSession::DespawnPlayer& despawn
        );

        /// Say goodbye to every player.
        ~NetServer();

        NetServer(const NetServer& other) = delete;
        NetServer& operator=(const NetServer& other) = delete;

        NetServer(NetServer && other) = delete;
        NetServer& operator=(NetServer && other) = delete;

    public:
        /**
         * @brief Take players on @p port; zero lets the system pick one.
         *
         * False when the port does not bind, which the socket logs.
         */
        bool open(uint16_t port);

        /// Move the connections' clocks on by @p seconds of wall time.
        void advance(float seconds) { m_host.update(seconds); }

        /// Handle what has arrived: joins, commands, messages and leaves.
        void receive(Scene& scene, ResourceManager& resources);

        /// Take the command that each player's entity runs in this tick.
        void beginTick(uint32_t tick);

        /// Remember where every player and its ground are at the end of @p tick, for rewind().
        void endTick(const Scene& scene, uint32_t tick);

        /// Send each player who has the Welcome a snapshot of this tick, or the scene to load when it does not have this world yet.
        void send(Scene& scene, uint32_t tick);

        /**
         * @brief The command that drives an entity in this tick.
         *
         * @param entity The entity about to be driven.
         * @return The command, or null when no player drives @p entity.
         */
        const InputCommand* commandFor(EntityId entity) const;

        /// The number of the player who drives @p entity, or NO_PLAYER when nobody does.
        PlayerId playerOf(EntityId entity) const;

        /**
         * @brief See NetSession::letDrive.
         *
         * False when nobody is seated as @p player.
         */
        bool letDrive(PlayerId player, EntityId entity);

        /**
         * @brief Put every player but @p shooter where @p shooter saw them, and moving ground that carries @p shooter, with the shooter on it.
         *
         * @param scene   The world to rewind.
         * @param shooter When no player drives it, nobody is moved.
         */
        void rewind(Scene& scene, EntityId shooter);

        /// Put back exactly what rewind moved.
        void restore(Scene& scene);

        /// Drop everything that names an entity; see NetSession::forgetWorld.
        void forgetWorld();

        /**
         * @brief Move the session to the world just loaded, and give every seated player a new entity in it (SpawnPlayer).
         *
         * A player that gets none is dropped.
         *
         * @param scene     The new world.
         * @param resources Passed to the game's SpawnPlayer.
         */
        void changeWorld(Scene& scene, ResourceManager& resources);

        /**
         * @brief Log that what @p player drove is gone, and how a game gives it another.
         *
         * For the offline player too.
         */
        static void logGone(PlayerId player);

        size_t playerCount() const { return m_seats.size(); }

        /// The port this is bound to.
        uint16_t localPort() const { return m_host.localPort(); }

        std::string describe() const;

        /// Take the messages that players sent since the last call, in the order each player sent them.
        std::vector<PlayerMessageEvent> drainMessages();

    private:
        struct Seat;  ///< What the server keeps for one seated player.

        /// What rewind moved.
        struct Rewound {
            EntityId  entity;
            Transform transform;
        };

    private:
        /**
         * @brief Build the snapshot of this tick for one seat, and send it.
         *
         * @param scene The world to describe.
         * @param seat  The player it is for.
         * @param tick  The server tick the snapshot carries.
         * @return What the snapshot holds, whether or not it was sent.
         */
        NetSnapshotStats sendSnapshot(Scene& scene, Seat& seat, uint32_t tick);

        /// Log what @p frame, the snapshots of one tick, left out for good, each reason once for as long as this server serves.
        void logLeftOut(const Scene& scene, const NetSnapshotStats& frame);

        /**
         * @brief Limit the scale of every Transform that snapshots describe to what the wire carries (netScale), so that both ends have the same one.
         *
         * @param scene The world about to be described.
         */
        void fitScalesToTheWire(Scene& scene);

        /**
         * @brief Answer the Join that m_event holds: check its Hello, then spawn its player and seat it, or refuse it.
         *
         * One that the game gives nothing gets no answer before the world's first tick.
         *
         * @param scene     The world a seated player is spawned into.
         * @param resources Passed to the game's SpawnPlayer.
         */
        void greet(Scene& scene, ResourceManager& resources);

        /**
         * @brief Check whether a client can be seated, and refuse it when it cannot.
         *
         * @param hello The Hello of the Join.
         * @return False when a refusal was sent.
         */
        bool vetHello(const HelloBody& hello);

        /// Whether the sender of @p hello loaded the world the server is in.
        bool loadedCurrentWorld(const HelloBody& hello) const;

        /**
         * @brief Refuse the Join that m_event holds, as a game or a world other than this one's.
         *
         * Only the first is logged, as anyone can send a Hello.
         *
         * @param reason What the guest is told.
         * @param why    What the log says, after the guest's address.
         * @return False, for vetHello() to return.
         */
        bool turnAway(NetRefusal reason, const std::string& why);

        /// Refuse the Join that m_event holds, and tell the guest @p reason.
        void refuse(NetRefusal reason);

        /// Read the payload that m_event holds, from @p seat: which snapshots it confirms, and its commands.
        void readPayload(Seat& seat);

        /**
         * @brief Take one player's command packet: the tick the player was seeing, and their commands.
         *
         * One that does not decode is dropped.
         *
         * @param seat   The player who sent it.
         * @param reader The packet, already read past its kind.
         */
        void acceptCommands(Seat& seat, Network::BitReader& reader);

        /// Tell @p seat the scene that the session is in.
        void sendWorld(Seat& seat);

        /// Send @p seat the payload m_payload holds, written by @p writer.
        void sendPayload(Seat& seat, const Network::BitWriter& writer);

        /**
         * @brief Ask the game which entity @p player drives in this world.
         *
         * @return The entity, or null when the game gives none, or one that another player drives, which is logged.
         */
        EntityId spawnFor(Scene& scene, ResourceManager& resources, PlayerId player);

        /**
         * @brief Find the number for the next player to be seated.
         *
         * @return The number, or NO_PLAYER when none is free.
         */
        PlayerId freePlayerId() const;

        /**
         * @brief Give @p seat another entity to drive, or none.
         *
         * Its input so far was for the one before.
         */
        void drive(Seat& seat, EntityId entity);

        /// Note what carries the character of @p seat at the end of @p tick (Seat::ground).
        void followGround(const Scene& scene, Seat& seat, uint32_t tick);

        /// The seat that drives @p entity, or null when none does.
        Seat* driverOf(EntityId entity) const;

        /**
         * @brief Despawn the player of @p peer and free its seat.
         *
         * @p why goes to the log.
         */
        void dropSeat(Scene& scene, ResourceManager& resources, Network::PeerId peer, const char* why);

        /**
         * @brief The seat of @p peer.
         *
         * Null is a fault, as the host names seated peers only.
         */
        Seat* seatOf(Network::PeerId peer);

    private:
        const NetGame&                   m_game;
        const NetSession::SpawnPlayer&   m_spawn;
        const NetSession::DespawnPlayer& m_despawn;

        Network::Host        m_host;
        Network::Host::Event m_event;    ///< Kept so its buffers are reused.
        std::vector<uint8_t> m_payload;  ///< Kept so its buffer is reused.

        std::vector<std::unique_ptr<Seat>> m_seats;
        std::vector<PlayerMessageEvent>    m_messages;  ///< Arrived and not taken yet.
        std::vector<InputCommand>          m_received;  ///< Of the packet being read. Kept for its capacity.

        NetSilenceMap        m_silence;  ///< Rebuilt once per send round.
        NetRewind            m_rewind;
        std::vector<Rewound> m_rewound;  ///< What the open rewind moved.

        uint32_t         m_maxPlayers      = 0;
        PlayerId         m_nextPlayer      = FIRST_PLAYER;
        uint8_t          m_worldGeneration = 0;      ///< The number of the world the session is in.
        bool             m_worldBegun      = false;  ///< Whether a tick has run in it.
        NetSnapshotStats m_lastSnapshot;
        uint32_t         m_refusedMismatch = 0;      ///< The joins that turnAway() refused.
        uint32_t         m_refusedFull     = 0;
        uint32_t         m_declined        = 0;      ///< The joins that the game gave nothing to drive.
        uint32_t         m_toldOversized   = 0;      ///< One bit for each type that was logged as larger than MAX_COMPONENT_BYTES.
        bool             m_toldUnmade      = false;  ///< That some entities have slots past what a client makes.
        bool             m_toldTooLarge    = false;  ///< That an entity is too large for a snapshot.
        bool             m_warnedScale     = false;
};

} // namespace Vkm::Engine

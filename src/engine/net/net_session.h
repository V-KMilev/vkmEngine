#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ecs/entity.h"
#include "net/net_role.h"
#include "net/player_id.h"

namespace Vkm::Network {
struct Address;
}

namespace Vkm::Engine {

enum class NetRefusal : uint8_t;

class Engine;
class EventBus;
class ResourceManager;
class Scene;
struct InputCommand;
struct Transform;

/**
 * @brief One end of a networked game: the server, a client, or a game played offline. Playing offline works like a session with one player, so the same game code serves both (docs/net/using.md).
 *
 * Only the Engine makes the calls that run a session. A game asks the questions below.
 */
class NetSession {
    public:
        /**
         * @brief Gives a player who joins the entity to drive, or returns a null entity to refuse the join. It is called again for every seated player when the session changes scene, without a DespawnPlayer before it. Offline it is called once for each world, for OFFLINE_PLAYER.
         */
        using SpawnPlayer = std::function<EntityId(Scene&, ResourceManager&, PlayerId)>;

        /// Undoes what SpawnPlayer did, when a player leaves or times out. It also runs for the offline player when a session opens in the same world, but not for the players there when a session closes.
        using DespawnPlayer = std::function<void(Scene&, ResourceManager&, PlayerId, EntityId)>;

        /**
         * @brief Puts every other player's root entity back where a shooter saw it, for one scope. Only read there: each Transform it moved is put back exactly at the end. Offline and on a client it does nothing.
         */
        class Rewind {
            public:
                /**
                 * @brief Rewind to the moment @p shooter was seeing when it made the command that runs now. A scope inside another changes nothing, and must name the same shooter.
                 *
                 * @param session The session whose players are rewound.
                 * @param scene   The world to rewind.
                 * @param shooter Stays where it is itself.
                 */
                Rewind(NetSession& session, Scene& scene, EntityId shooter);
                ~Rewind();

                Rewind(const Rewind& other) = delete;
                Rewind& operator=(const Rewind& other) = delete;

                Rewind(Rewind && other) = delete;
                Rewind& operator=(Rewind && other) = delete;

            private:
                NetSession& m_session;
                Scene&      m_scene;
        };

    public:
        NetSession();
        ~NetSession();

        NetSession(const NetSession& other) = delete;
        NetSession& operator=(const NetSession& other) = delete;

        NetSession(NetSession && other) = delete;
        NetSession& operator=(NetSession && other) = delete;

    public:
        /**
         * @brief Tell the session which world this end has loaded, before anything in it has run.
         *
         * A server tells each client to load it. A client that loads a world it was not told to leaves the session.
         *
         * @param fingerprint SceneLoad::fingerprint, or zero for a world that comes from no file, which is not compared.
         * @param scene       The world, just loaded.
         * @param path        The scene file, relative to the project. Empty for none.
         */
        void setWorld(uint64_t fingerprint, const Scene& scene, const std::string& path = {});

        /**
         * @brief Take the scene that the server has moved to and this end must load. It is given once.
         *
         * @return The path, relative to the project, or an empty string when there is none.
         */
        std::string consumeSceneToLoad();

        /// Tell the session that the scene consumeSceneToLoad() gave did not load. This end then leaves the session.
        void worldFailed();

        /**
         * @brief Tell the session which game this end plays, which the other end must play too. Not during a session.
         *
         * @param tickRate    Ticks a second, up to Config::MAX_TICK_RATE. No session opens at zero.
         * @param maxLag      The longest round trip this end makes up for, in seconds (Project::maxLag).
         * @param actionCount How many actions the project has, and each command carries.
         * @param actionNames InputMap::actionFingerprint().
         */
        void setGame(uint32_t tickRate, float maxLag, uint32_t actionCount, uint64_t actionNames);

        /**
         * @brief Never host or join from now on. host() and connect() then return false, and the first of them logs @p why at Warning.
         *
         * @param why What the user is told: the host knows how its game is played with others.
         */
        void stayOffline(std::string why);

        /**
         * @brief Host the game that setGame() named. A server has no player of its own.
         *
         * @param port       The UDP port to bind; zero takes any free one.
         * @param maxPlayers A join past the last seat is refused.
         * @return False when the port cannot be bound, @p maxPlayers is zero, setGame() was not called, or this end stays offline; ending() says which.
         */
        bool host(uint16_t port, uint32_t maxPlayers);

        /**
         * @brief Join a server, to play the game that setGame() named. A refusal comes later, and changes the role.
         *
         * @param server The address of the server.
         * @return False when @p server is the null address, no socket opens, setGame() was not called, or this end stays offline; ending() says which.
         */
        bool connect(const Network::Address& server);

        /// Say goodbye and go back to Offline. The entities the session made on a client are destroyed in the next frame.
        void close();

        /// Set what the game does when a player joins, and when one leaves. Call it before host().
        void onSpawn(SpawnPlayer spawn, DespawnPlayer despawn);

    public:
        NetRole role() const;
        bool    isOffline() const;

        /// Whether this end was a client whose session has ended, and has not been closed since.
        bool    isDisconnected() const;

        /// Always true on a server, and on a client from the Welcome until the connection ends. False offline.
        bool isPlaying() const;

        /// Why the last session ended or would not open. NetEnd::None once one has opened.
        NetEnd ending() const;

        /// Why the server refused this end, when ending() is NetEnd::Refused.
        NetRefusal refusal() const;

        /// The number of this end's own player: OFFLINE_PLAYER once it is seated offline, and NO_PLAYER on a server or before the player has a seat.
        PlayerId localPlayer() const;

        /// The port this end is bound to.
        uint16_t localPort() const;

        /// The entity this end's player drives. Null on a server, and before the player has a seat and a world.
        EntityId localEntity() const;

        /// The round trip to the server, in seconds. Zero on a server or offline.
        float roundTrip() const;

        /// How many ticks back a correction can make this end replay. Zero for one that is never corrected.
        uint32_t replayTicks() const;

        /**
         * @brief How many players this end knows of.
         *
         * @return Every seated player on a server. A client, and a game offline, knows only its own.
         */
        size_t playerCount() const;

    public:
        /**
         * @brief Whether this end decides what happens to an entity. A server and a game offline decide everything, and a client its own character, what it leases, what the server does not name, and what each end runs for itself (runsAtEachEnd).
         *
         * During a replay a client says yes only to what it predicts, and a Disconnected end says no to the server's world.
         *
         * @param scene  The world @p entity is in.
         * @param entity A client never simulates a null id.
         * @return Whether this end decides.
         */
        bool simulates(const Scene& scene, EntityId entity) const;

        /**
         * @brief Make a client simulate bodies that its character pushes, until a fixed time after the last call that named them. Pass all the bodies every tick.
         *
         * @param scene    The world the bodies are in.
         * @param entities What this end simulates anyway is skipped.
         */
        void lease(const Scene& scene, const std::vector<EntityId>& entities);

        /**
         * @brief Send the server something that must arrive, such as a move or a choice in a lobby. It arrives once and in order, as a PlayerMessageEvent, unless the session ends while it is on its way. Offline it comes back to this end.
         *
         * @param bytes Only the game knows what they mean.
         * @param size  From 1 to Network::MAX_MESSAGE_BYTES.
         * @return False when nothing is sent: on a server or a disconnected end, for a bad size, or while too many messages are not acknowledged.
         */
        bool sendMessage(const uint8_t* bytes, size_t size);

        /**
         * @brief Whether an entity belongs to the player at this end.
         *
         * @param entity The entity asked about.
         * @return True for localEntity(), and offline for every entity when the game seated no player. Never true on a server.
         */
        bool isMine(EntityId entity) const;

        /**
         * @brief Whether a seated player drives an entity, so that a spawn gives each player another one.
         *
         * @param entity The character that a spawn is about to give out.
         * @return False in every role but a server's.
         */
        bool isDriven(EntityId entity) const;

        /**
         * @brief The input that drives an entity in this tick.
         *
         * @param entity The entity about to be driven.
         * @return The command. All zeros for an entity that no player drives.
         */
        const InputCommand& commandFor(EntityId entity) const;

        /// True while a tick that already happened is being run again.
        bool isReplaying() const;

        /**
         * @brief Build a prefab here and on every client, also on those that join later. To undo it, destroy the root. A client is refused.
         *
         * @param scene     The world to build into.
         * @param resources Loads the assets the prefab names.
         * @param prefab    Relative to the project. On a server it must name nothing outside the project (isSayable).
         * @param at        On a server it must be finite, with a rotation that is not zero and a scale within NET_MAX_SCALE.
         * @return The instance root, or a null id when nothing was built.
         */
        EntityId spawn(
            Scene& scene,
            ResourceManager& resources,
            const std::string& prefab,
            const Transform& at
        );

        /**
         * @brief How far behind the newest snapshot this end draws what it interpolates.
         *
         * @return In ticks. Zero on a server and offline.
         */
        float renderDelay() const;

        /**
         * @brief The time in the server's world of the moment this end draws. Use it for what moves by the clock and must look the same at every end, such as waves.
         *
         * Offline and on a server it stops with the game, and inside a tick it is that tick's own time.
         *
         * @param tick  Clock::tick.
         * @param alpha How far past that tick the frame is, in ticks (Clock::fixedAlpha).
         * @param step  In seconds (Clock::fixedStep).
         * @return In seconds.
         */
        double worldTime(uint32_t tick, float alpha, float step) const;

        /**
         * @brief How much faster than the wall clock this end should run its ticks.
         *
         * @return The factor on the tick rate. One except on a playing client.
         */
        float pacing() const;

        /**
         * @brief Describe the session in one line, for a log or the screen.
         *
         * @return The line.
         */
        std::string describe() const;

    private:
        friend class Engine;

        /**
         * @brief Adds what is left of each correction to the scene, for one scope. No tick may run inside it.
         */
        class Drawn {
            public:
                /**
                 * @brief Shrink each correction a little, and add what is left to the scene.
                 *
                 * @param session   The session that keeps the corrections.
                 * @param scene     The world about to be drawn.
                 * @param deltaTime The frame's seconds.
                 */
                Drawn(NetSession& session, Scene& scene, float deltaTime);
                ~Drawn();

                Drawn(const Drawn& other) = delete;
                Drawn& operator=(const Drawn& other) = delete;

                Drawn(Drawn && other) = delete;
                Drawn& operator=(Drawn && other) = delete;

            private:
                NetSession& m_session;
                Scene&      m_scene;
        };

        struct Impl;  ///< The server or the client while a session is open, and what is kept between sessions.

    private:
        /// Move the connection's timers on by @p seconds of wall time, also while the simulation is paused.
        void advance(float seconds);

        /**
         * @brief Apply everything that has arrived. Once a frame, before the ticks.
         *
         * @param scene     The world to apply it to.
         * @param resources Loads a spawned player's assets.
         */
        void receive(Scene& scene, ResourceManager& resources);

        /// Whether the server spawned a prefab that this client has yet to build.
        bool spawnWaits(const Scene& scene) const;

        /// Build one of those prefabs (NetClient::buildSpawn).
        void buildSpawn(Scene& scene, ResourceManager& resources);

        /**
         * @brief While this end is offline, seat its own player through the game's spawn, once a world. Once a frame after receive(), and only while the world is played.
         *
         * @param scene     The world the player is seated in.
         * @param resources Loads what the spawn builds.
         */
        void seatOfflinePlayer(Scene& scene, ResourceManager& resources);

        /// Let go of the player seated offline, when the world was replaced or a session opened in it.
        void releaseOfflinePlayer(Scene& scene, ResourceManager& resources);

        /**
         * @brief Queue the messages sent since the last call, as PlayerMessageEvent, for the next flush. Once a frame, after receive().
         */
        void deliver(EventBus& events);

        /**
         * @brief Move what only the server simulates to where it was at the moment being drawn. Does nothing except on a client.
         *
         * @param scene     The world to write the poses into.
         * @param deltaTime Real seconds since the last frame.
         */
        void interpolate(Scene& scene, float deltaTime);

        /**
         * @brief The commands of the ticks that must run again after a correction.
         *
         * @return Oldest first. Empty when nothing must run again.
         */
        const std::vector<InputCommand>& replayCommands() const;

        /// Take one of replayCommands(), for a tick that runs again. beginTick() would queue it to be sent a second time.
        void beginReplayTick(const InputCommand& command);

        /// Finish the replay, and empty replayCommands().
        void endReplay(Scene& scene);

        /**
         * @brief Take the command that this tick runs with. In each tick, after InputMap::beginTick and before the systems.
         *
         * @param tick    The tick about to run.
         * @param command What the local player did in it.
         */
        void beginTick(uint32_t tick, const InputCommand& command);

        /**
         * @brief Record where the tick that just ran left the players, to compare it with what the other end says later. In each tick, after the systems.
         *
         * @param scene The world as this tick left it.
         * @param tick  The tick that ran.
         */
        void endTick(Scene& scene, uint32_t tick);

        /// Send what this frame produced, when a send is due. Once a frame, after the ticks. It also reports components that can never be sent (NetSilenceWatch).
        void send(Scene& scene, uint32_t tick);

        /// Whether this end was given a game to play. When not, that is logged and ending() says so.
        bool hasGame();

        /// Whether this end may host or join. When not, the first refusal is logged and ending() says so.
        bool mayOpen();

        /// Give up opening a session, and let ending() say @p why. Returns false, for host() and connect() to return.
        bool refuseToOpen(NetEnd why);

        /**
         * @brief End a client's session as NetRole::Disconnected, and let ending() say @p why. What the session made stays until close().
         */
        void disconnect(NetEnd why);

        /// Destroy the server or the client, which says goodbye as it goes, and make the next send go at once.
        void end();

        /**
         * @brief Drop everything that names an entity, because the new world uses the same slots and generations (Scene::epoch). The seats stay.
         */
        void forgetWorld();

        void beginRewind(Scene& scene, EntityId shooter);
        void endRewind(Scene& scene);

    private:
        std::unique_ptr<Impl> m_impl;
};

} // namespace Vkm::Engine

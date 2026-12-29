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
#include "vkm_network/link.h"

namespace Vkm::Network {
struct Address;
}

namespace Vkm::Engine {

class Engine;
class EventBus;
class ResourceManager;
class Scene;
struct InputCommand;
struct Project;
struct Transform;

/**
 * @brief One end of a networked game: the server, a client, or a game played offline.
 *
 * Playing offline works like a session with one player, so the same game code serves both (docs/net/using.md).
 *
 * Only the Engine makes the calls that run a session. A game asks the questions below.
 */
class NetSession {
    public:
        /**
         * @brief Gives a player who joins the entity to drive, or returns a null entity to refuse the join.
         *
         * An entity that another player drives refuses it too, with an error in the log. It is called again for every seated player, in the order they joined, when the session changes scene, without a DespawnPlayer before it. Offline it is called once for each world, for FIRST_PLAYER. During play, letDrive() gives the player another.
         */
        using SpawnPlayer = std::function<EntityId(Scene&, ResourceManager&, PlayerId)>;

        /**
         * @brief Undoes what SpawnPlayer did, when a player leaves or times out.
         *
         * The entity is the one it drives by then, null when it drives nothing. Without a DespawnPlayer, that entity is destroyed.
         *
         * It also runs for the offline player when a session opens in the same world, but not for the players there when a session closes.
         */
        using DespawnPlayer = std::function<void(Scene&, ResourceManager&, PlayerId, EntityId)>;

        /**
         * @brief Puts every other player's root entity back where a shooter saw it, for one scope, and a shooter on moving ground back with that ground.
         *
         * Only read there: each Transform it moved is put back exactly at the end. Offline and on a client it does nothing.
         */
        class Rewind {
            public:
                /**
                 * @brief Rewind to the moment @p shooter was seeing when it made the command that runs now.
                 *
                 * A scope inside another changes nothing, and must name the same shooter.
                 *
                 * @param session The session whose players are rewound.
                 * @param scene   The world to rewind.
                 * @param shooter Read its place inside the scope: it stays where it is, unless moving ground carries it.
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
         * @brief Take the scene that the server is in and this end must load.
         *
         * It is given once.
         *
         * @return The path, relative to the project, or an empty string when there is none.
         */
        std::string consumeSceneToLoad();

        /**
         * @brief Tell the session that the scene consumeSceneToLoad() gave did not load.
         *
         * This end then leaves the session.
         */
        void worldFailed();

        /**
         * @brief Tell the session which game this end plays, which the other end must play too.
         *
         * Not during a session.
         *
         * @param project     Its version, tick rate, longest lag and port.
         * @param actionCount How many actions it has, and each command carries.
         * @param actionNames InputMap::actionFingerprint().
         */
        void setGame(const Project& project, uint32_t actionCount, uint64_t actionNames);

        /**
         * @brief Never open a session from now on.
         *
         * serve(), host() and connect() then return false, and the first of them logs @p why at Warning.
         *
         * @param why What the user is told: the host knows how its game is played with others.
         */
        void stayOffline(std::string why);

        /**
         * @brief Serve the game that setGame() named.
         *
         * A server has no player of its own.
         *
         * @param port       The UDP port to bind; zero takes any free one.
         * @param maxPlayers A join past the last seat is refused.
         * @return False when the port cannot be bound, @p maxPlayers is zero, setGame() was not called, or this end stays offline; ending() says which.
         */
        bool serve(uint16_t port, uint32_t maxPlayers);

        /**
         * @brief Join a server, to play the game that setGame() named.
         *
         * A refusal comes later, and changes the role.
         *
         * @param server The address of the server.
         * @return False when @p server is the null address, no socket opens, setGame() was not called, or this end stays offline; ending() says which.
         */
        bool connect(const Network::Address& server);

        /**
         * @brief Join the server that an address in words names, to play the game that setGame() named.
         *
         * A refusal comes later, and changes the role.
         *
         * No frame waits for the address: it is found on a thread of its own, while the session is a Client that joins. A host given as a name is looked up; one given as numbers is read. When nothing is found the session ends as NetEnd::NoAddress.
         *
         * @param address As a player types it: "host", where the project's port is meant, or "host:port".
         * @return False when setGame() was not called, or this end stays offline; ending() says which.
         */
        bool connect(const std::string& address);

        /**
         * @brief Host the game from this end: start the game's server (Roots::serverProgram) beside this program, on the open project and its port, and join it.
         *
         * Leaving the session stops that server. No frame waits for it to end, but the next host() and the program's end do.
         *
         * The join waits while the server starts, up to NET_LOADING_SECONDS.
         *
         * @return False on a server, which goes on serving. Also when no server starts or no socket opens, the project's port is zero, setGame() was not called, or this end stays offline; ending() then says which.
         */
        bool host();

        /**
         * @brief Say goodbye and go back to Offline.
         *
         * The entities the session made on a client are destroyed in the next frame.
         */
        void close();

        /**
         * @brief Set what the game does when a player joins, and when one leaves.
         *
         * Call it before serve().
         */
        void onSpawn(SpawnPlayer spawn, DespawnPlayer despawn = {});

    public:
        NetRole role() const;
        bool    isOffline() const;

        /// Whether this end was a client whose session has ended, and has not been closed since.
        bool    isDisconnected() const;

        /**
         * @brief Always true on a server, and on a client from the Welcome until the connection ends.
         *
         * False offline.
         */
        bool isPlaying() const;

        /**
         * @brief Whether this end joins or plays in a server's world and has not heard yet how it stands.
         *
         * True until the first snapshot of each world, or until the session ends.
         */
        bool awaitsSnapshot() const;

        /**
         * @brief Why the last session ended or would not open.
         *
         * NetEnd::None once one has opened.
         */
        NetEnd ending() const;

        /// The number of this end's own player: FIRST_PLAYER once it is seated offline, and NO_PLAYER on a server or before the player has a seat.
        PlayerId localPlayer() const;

        /// The port this end is bound to.
        uint16_t localPort() const;

        /**
         * @brief The entity this end's player drives.
         *
         * Null on a server, on a client before the first snapshot of a world, and while the player drives nothing (letDrive).
         */
        EntityId localEntity() const;

        /**
         * @brief The link to the server: its round trip, and how many of the server's packets were taken and missed.
         *
         * All zero on a server or offline.
         */
        Network::Link link() const;

        /**
         * @brief How many ticks back a correction can make this end replay.
         *
         * Zero for one that is never corrected.
         */
        uint32_t replayTicks() const;

        /**
         * @brief How many players this end knows of.
         *
         * @return Every seated player on a server. A client, and a game offline, knows only its own.
         */
        size_t playerCount() const;

    public:
        /**
         * @brief Whether this end decides what happens to an entity: the one question that says who moves what.
         *
         * A server and a game offline decide everything. A client decides over its own character, over what it leases, and over all that the server never tells it of: what only this end has, and what each end moves for itself (movesAtEachEnd).
         *
         * During a replay a client says yes only to what it predicts. A Disconnected end says no to what the server moved.
         *
         * @param scene  The world @p entity is in.
         * @param entity A client never simulates a null id.
         * @return Whether this end decides.
         */
        bool simulates(const Scene& scene, EntityId entity) const;

        /**
         * @brief Whether this end draws an entity between the poses that the server sent, so that it stands where the frame falls and not where the last tick left it.
         *
         * @param scene  The world @p entity is in.
         * @param entity The entity asked about.
         * @return True on a client alone, for what the server has moved and this end does not predict.
         */
        bool isInterpolated(const Scene& scene, EntityId entity) const;

        /**
         * @brief Make a client simulate bodies that its character pushes, until a fixed time after the last call that named them.
         *
         * Pass all the bodies every tick.
         *
         * @param scene    The world the bodies are in.
         * @param entities What this end simulates anyway is skipped.
         */
        void lease(const Scene& scene, const std::vector<EntityId>& entities);

        /**
         * @brief The slot by which a message names an entity to the server.
         *
         * Offline it answers as on a client, so that a game finds the same there.
         *
         * @param scene  The world @p entity is in.
         * @param entity May be null.
         * @return The server's slot, or 0 for none: an entity that is gone, one that only this end has, or one below the root of a prefab that was built during play.
         */
        uint32_t slotOf(const Scene& scene, EntityId entity) const;

        /**
         * @brief Send the server the bytes of a message, which GameNet::send() writes for a game.
         *
         * It arrives once and in order, as a PlayerMessageEvent, unless the session ends while it is on its way. Offline it comes back to this end.
         *
         * @param bytes As the PlayerMessageEvent carries them.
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
         * @brief The number of the player who drives an entity.
         *
         * @param entity The entity asked about.
         * @return NO_PLAYER when nobody drives it, and on a client for every entity but its own player's.
         */
        PlayerId playerOf(EntityId entity) const;

        /**
         * @brief The entity that a player drives where they use @p entity, such as the character whose gun it is.
         *
         * No player drives a part that every end has for itself (runsAtEachEnd), so what is above it counts. An entity that the server tells of counts itself, as a rider in a kart does.
         *
         * @param scene  The world @p entity is in.
         * @param entity May be null.
         * @return What to ask isMine(), playerOf() and commandFor() about: @p entity itself when a player drives it.
         */
        EntityId ownerOf(const Scene& scene, EntityId entity) const;

        /**
         * @brief Whether a player drives an entity, so that a spawn gives each player another one.
         *
         * @param entity The character that a spawn is about to give out.
         * @return Whether playerOf() names one.
         */
        bool isDriven(EntityId entity) const;

        /**
         * @brief Let a player drive another entity from now on, as after a respawn or in a vehicle.
         *
         * The server's call, and a game's offline; a client is refused.
         *
         * The one it drove before stays in the world, driven by nobody, until the game destroys it or gives it out again. Input made for one never reaches the other.
         *
         * @param player As SpawnPlayer, a PlayerMessageEvent and playerOf() name it.
         * @param entity A player who drove it until now drives nothing. Null lets @p player drive nothing.
         * @return False when @p player is not seated.
         */
        bool letDrive(PlayerId player, EntityId entity);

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
         * @brief Build a prefab here and on every client, also on those that join later.
         *
         * To undo it, destroy the root. A client is refused.
         *
         * A FollowCamera that starts to follow the root's body looks the way @p at faces, at every end (Rigidbody::teleportFacing).
         *
         * @param scene     The world to build into.
         * @param resources Loads the assets the prefab names.
         * @param prefab    Relative to the project. On a server it must name nothing outside the project (isSayable).
         * @param at        On a server it must be finite, with a rotation that is not zero and a scale within NET_MAX_SCALE.
         * @return The instance root, or a null id when nothing was built.
         */
        EntityId instantiateShared(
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
         * @brief The time in the server's world of the moment this end draws.
         *
         * Use it for what moves by the clock and must look the same at every end, such as waves.
         *
         * Offline and on a server it is this end's own time, which stops with the game. In a world whose server is gone it goes on from the server's, so that nothing in it jumps. On a client, inside a tick it is the time at which the server runs that tick's command, so that a prediction decides as the server does.
         *
         * @param own  What this end has simulated, in seconds (Clock::simTime).
         * @param step In seconds (Clock::fixedStep).
         * @return In seconds.
         */
        double worldTime(double own, float step) const;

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
         * @brief Adds what is left of each correction to the scene, for one scope.
         *
         * No tick may run inside it.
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
         * @brief Take everything that has arrived.
         *
         * A client applies what it says of this end's own part, and interpolate() the rest. Once a frame, before the ticks.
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
         * @brief While this end is offline, seat its own player through the game's spawn, once a world.
         *
         * Once a frame after receive(), and only while the world is played.
         *
         * @param scene     The world the player is seated in.
         * @param resources Loads what the spawn builds.
         */
        void seatOfflinePlayer(Scene& scene, ResourceManager& resources);

        /// Let go of the player seated offline, when the world was replaced or a session opened in it.
        void releaseOfflinePlayer(Scene& scene, ResourceManager& resources);

        /**
         * @brief Queue the messages sent since the last call, as PlayerMessageEvent, for the next flush.
         *
         * Once a frame, after receive(). The entities that they name are looked up in @p scene as the game reads them.
         */
        void deliver(const Scene& scene, EventBus& events);

        /**
         * @brief Bring what only the server simulates to the moment being drawn: where it was, and what the server said of it up to then.
         *
         * Does nothing except on a client.
         *
         * @param scene     The world to write it into.
         * @param deltaTime Real seconds since the last frame.
         */
        void interpolate(Scene& scene, float deltaTime);

        /**
         * @brief The commands of the ticks that must run again after a correction.
         *
         * @return Oldest first. Empty when nothing must run again.
         */
        const std::vector<InputCommand>& replayCommands() const;

        /**
         * @brief Take one of replayCommands() for a tick that runs again, until endTick(), in place of beginTick(), which would send it a second time.
         *
         * @param scene   What carries the player's character goes back to where it was drawn in that tick.
         * @param command The next of replayCommands().
         */
        void beginReplayTick(Scene& scene, const InputCommand& command);

        /// Finish the replay, and empty replayCommands().
        void endReplay(Scene& scene);

        /**
         * @brief Take the command that this tick runs with.
         *
         * In each tick, after InputMap::beginTick and before the systems.
         *
         * @param tick    The tick about to run.
         * @param command What the local player did in it.
         * @param before  How many ticks it falls before the frame (Clock::ticksToFrame).
         */
        void beginTick(uint32_t tick, const InputCommand& command, float before);

        /**
         * @brief Record where the tick that just ran left the players, to compare it with what the other end says later.
         *
         * In each tick, after the systems.
         *
         * @param scene The world as this tick left it.
         * @param tick  The tick that ran.
         */
        void endTick(Scene& scene, uint32_t tick);

        /**
         * @brief Send what this frame produced, when a send is due.
         *
         * Once a frame, after the ticks. It also reports components that can never be sent (NetSilenceWatch).
         */
        void send(Scene& scene, uint32_t tick);

        /**
         * @brief Whether this end was given a game to play.
         *
         * When not, that is logged and ending() says so.
         */
        bool hasGame();

        /**
         * @brief Whether this end may host or join.
         *
         * When not, the first refusal is logged and ending() says so.
         */
        bool mayOpen();

        /// Give up opening a session, let ending() say @p why, and return false for serve(), host() and connect() to return.
        bool refuseToOpen(NetEnd why);

        /// Open a client to @p server from a session already closed, returning false as connect() does.
        bool join(const Network::Address& server);

        /// End the client as receive() found it ended: try again while the server this end started may still be starting, else disconnect.
        void clientEnded();

        /**
         * @brief End a client's session as NetRole::Disconnected, and let ending() say @p why.
         *
         * What the session made stays until close().
         */
        void disconnect(NetEnd why);

        /// Destroy the server or the client, which says goodbye as it goes, stop the server this end started, and make the next send go at once.
        void end();

        /**
         * @brief Drop everything that names an entity, because the new world uses the same slots and generations (Scene::epoch).
         *
         * The seats stay.
         */
        void forgetWorld();

        void beginRewind(Scene& scene, EntityId shooter);
        void endRewind(Scene& scene);

    private:
        std::unique_ptr<Impl> m_impl;
};

} // namespace Vkm::Engine

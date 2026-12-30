#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_network/address.h"
#include "vkm_network/bit_stream.h"
#include "vkm_network/guest.h"

#include "ecs/component/physics/character_controller.h"
#include "ecs/entity.h"
#include "input/input_command.h"
#include "net/latency/interpolation.h"
#include "net/latency/pacing.h"
#include "net/latency/state_copy.h"
#include "net/net_role.h"
#include "net/player_id.h"
#include "net/replication/snapshot.h"
#include "net/wire/protocol.h"

namespace Vkm::Engine {

class NetNames;
class Scene;
class ResourceManager;
struct NetGame;
struct NetSpawn;
struct SnapshotHeader;

/**
 * @brief The client's half of a NetSession, for one session.
 *
 * It predicts what this end drives, corrects that from the server's snapshots, and draws everything else a little late.
 */
class NetClient {
    public:
        /**
         * @brief How far one body is drawn from where it is simulated, while the two ease together.
         */
        struct DrawCorrection {
            EntityId  entity;
            glm::vec3 offset{0.0f};  ///< The drawn position minus the simulated one.
        };

    public:
        /**
         * @brief Make a client that plays @p game.
         *
         * It joins nothing until open().
         *
         * @param game  The session's game and world. It must outlive this.
         * @param names The session's names for the server's slots. It must outlive this.
         */
        NetClient(const NetGame& game, NetNames& names);

        /// Say goodbye to the server.
        ~NetClient();

        NetClient(const NetClient& other) = delete;
        NetClient& operator=(const NetClient& other) = delete;

        NetClient(NetClient && other) = delete;
        NetClient& operator=(NetClient && other) = delete;

    public:
        /// Ask @p server to let this end join, or log why no socket would open and return false.
        bool open(const Network::Address& server);

        /**
         * @brief Find the server on a thread of its own, as neither a frame nor the program's end may wait for it, and then open() to it from receive().
         *
         * @param address What @p find looks up, for the log.
         * @param find    Gives the server, or the null address when there is none. It may wait for the system's lookup, and can outlive this and the session, so it owns all it uses.
         */
        void lookUp(std::string address, std::function<Network::Address()> find);

        /// Move the connection's clocks on by @p seconds of wall time.
        void advance(float seconds) { m_guest.update(seconds); }

        /**
         * @brief Handle what has arrived: the server that lookUp() found, and then the server's packets.
         *
         * @param scene     The world a Welcome or a snapshot is applied to.
         * @param resources Loads the assets of the prefab that this end's entity is spawned as.
         * @return False when the session has ended; ending() says why.
         */
        bool receive(Scene& scene, ResourceManager& resources);

        /**
         * @brief Build one prefab that the server spawned, the one with the lowest slot (buildSpawnAt).
         *
         * The entity this end drives does not wait for this: it is built as soon as a snapshot spawns it, as the frame's ticks run it.
         *
         * @param scene     The world holding the root.
         * @param resources Loads the assets the prefab names.
         */
        void buildSpawn(Scene& scene, ResourceManager& resources);

        /**
         * @brief Send the commands the server has not received.
         *
         * Does nothing before the Welcome.
         */
        void send();

        /// Whether this end predicts @p entity: its own entity, or one it leases.
        bool predicts(EntityId entity) const;

        /// See NetSession::lease.
        void lease(const Scene& scene, const std::vector<EntityId>& entities);

        /**
         * @brief Count every lease down by one tick.
         *
         * The next receive() gives a body whose lease ran out back to the server's state. Does nothing during a replay.
         */
        void ageLeases();

        /**
         * @brief Keep @p command until the server says it ran it.
         *
         * @param command What the player did in the tick.
         * @param before  How many ticks it falls before the frame.
         */
        void beginTick(const InputCommand& command, float before);

        /// Record where this end's own entity is at the end of @p tick.
        void endTick(const Scene& scene, uint32_t tick);

        /// Begin to run @p tick again, with what carries this end's character where it was drawn in that tick.
        void beginReplayTick(Scene& scene, uint32_t tick);

        /**
         * @brief Finish the replay, and set how far each predicted body is drawn from where the replay put it.
         *
         * The view of one the server made jump goes with it at once.
         */
        void endReplay(Scene& scene);

        /**
         * @brief Move the drawn clock on, and bring what this end does not predict to it: what the server said of it up to then, and its poses in between.
         *
         * @param scene     The world to write into.
         * @param deltaTime The frame's real seconds.
         */
        void interpolate(Scene& scene, float deltaTime);

        /**
         * @brief Shrink every drawn offset a little.
         *
         * @param scene     The world about to be drawn. The offset of an entity that is gone from it is dropped.
         * @param deltaTime The frame's seconds.
         * @return The offsets that are left.
         */
        const std::vector<DrawCorrection>& workOffCorrections(const Scene& scene, float deltaTime);

        /// Drop everything that names an entity; see NetSession::forgetWorld.
        void forgetWorld();

        /// See NetSession::consumeSceneToLoad.
        std::string consumeSceneToLoad();

        /// Whether the server is in a world that this end does not play in yet.
        bool awaitingWorld() const { return m_world.named; }

        /**
         * @brief Start to play in the world the server named, which was just loaded.
         *
         * @return False, after logging why, when it is not the world the server has. The session then ends.
         */
        bool completeWorld();

        /// See NetSession::sendMessage.
        bool sendMessage(const uint8_t* bytes, size_t size) { return m_guest.say(bytes, size); }

        std::string describe() const;

    public:
        PlayerId localPlayer() const { return m_localPlayer; }
        EntityId localEntity() const { return m_localEntity; }

        /// True from the Welcome until the session ends.
        bool isPlaying() const { return m_localPlayer != NO_PLAYER; }

        /// Why the session ended, once receive() has returned false.
        NetEnd ending() const { return m_ending; }

        /// The link to the server, as NetSession::link gives it.
        Network::Link link() const { return m_guest.link(); }

        uint16_t localPort() const { return m_guest.localPort(); }

        const std::vector<InputCommand>& replayCommands() const { return m_prediction.replay; }

        bool isReplaying() const { return m_prediction.replaying; }

        float renderDelay() const { return m_interpolation.behindTicks(); }

        /// Whether a snapshot of this world has arrived, so that drawnTick() is a tick of the server's.
        bool drawingServerTicks() const { return m_interpolation.started(); }

        double drawnTick() const { return m_interpolation.renderTick(); }

        /// See NetSession::isInterpolated.
        bool isInterpolated(const Scene& scene, EntityId entity) const;

        /**
         * @brief The server tick that runs the command of one of this end's ticks, as the newest snapshot says.
         *
         * @param tick A tick of this end's.
         * @return In the server's ticks. Empty before the server has run any command of this end's.
         */
        std::optional<double> serverTickOf(uint32_t tick) const;

        float pacing() const { return m_prediction.pacing.scale(); }

    private:
        /// A body this end simulates because its character touches it.
        struct Lease {
            EntityId     entity;
            uint32_t     ticks = 0;     ///< How many more ticks it lasts.
            bool         isNew = true;  ///< Whether no snapshot has come since it began. The body goes on from the moment drawn, and the next one eases it to the newest.
            NetStateCopy shown;         ///< The body as the server says it is at the tick drawn, to which it goes back.
        };

        /// Where a body was last drawn, before what the server says of it takes its place.
        struct DrawnFrom {
            EntityId  entity;
            glm::vec3 drawn{0.0f};
        };

        /// A snapshot that has arrived, until it is shown.
        struct Waiting {
            uint32_t             tick = 0;  ///< The server tick it describes.
            std::vector<uint8_t> payload;   ///< As it arrived, headers included.
            NetSnapshotOutline   outline;   ///< Of its body.
        };

        /// Where the tick of one command left this end's own entity.
        struct Outcome {
            double                             drawn = 0.0;     ///< The server's tick that the rest of the world was drawn at in this one.
            glm::vec3                          position{0.0f};
            uint64_t                           state = 0;       ///< What else it predicts of the entity (predictedState). Zero where the tick did not run on it or its answer was taken back, so that any answer runs the ticks since.
            std::optional<CharacterController> controller;      ///< As this end had it after the tick, for a replay to start from what the wire leaves out.
        };

        /**
         * @brief Everything a client keeps to predict and to be corrected, dropped together when the session ends or its world changes.
         */
        struct Prediction {
            std::vector<InputCommand>   commands;           ///< Of consecutive ticks, oldest first: those after the newest tick the server has run, that tick itself, and those before it that the server has not heard.
            std::vector<Outcome>        outcomes;           ///< Of the tick of each command.
            float                       error     = 0.0f;   ///< At the last comparison with the server's answer, in meters.
            std::vector<InputCommand>   replay;             ///< The commands a replay is running again.
            bool                        replaying = false;
            bool                        corrected = false;  ///< That the server's answer was taken over a prediction, until endReplay() or a newer snapshot of the same frame, which takes it back.

            EntityId                    ground;             ///< What carries this end's character, as the server says (NetServer::Seat::ground). Null for what this end predicts too.
            glm::vec3                   carried{0.0f};      ///< How far that carries the character from where the server has it until it is drawn here.
            float                       carriedOn = 0.0f;   ///< By how much the last answer changed that, in meters.

            uint32_t                    heard = 0;  ///< The newest command tick the server says has arrived.

            uint32_t                    ranServerTick = 0;  ///< The tick of the newest snapshot that named a command the server ran.
            uint32_t                    ranClientTick = 0;  ///< The tick of that command, which the server ran in ranServerTick. Zero before it ran one.

            NetPacing                   pacing;

            std::vector<Lease>          leases;    ///< The bodies this end predicts besides its own entity.
            std::vector<Lease>          released;  ///< They ran out since the last receive(), and the next one gives the bodies back.
            std::vector<DrawnFrom>      returned;  ///< The bodies given back in this frame, which interpolate() eases.

            NetStateCopy                saved;     ///< What this end predicted, while a snapshot is read over it.
            NetStateCopy                answered;  ///< This end's own entity as the server last said it is, to which it goes back once this end drives another.
            NetStateCopy                aside;     ///< The leased bodies as this end has them, while show() reads the server's.
            std::vector<DrawCorrection> corrections;

            bool warnedNoReplay = false;  ///< That the round trip is too long for a replay. Cleared when an answer can be compared again.

            /// Drop the @p count oldest commands.
            void drop(size_t count);
        };

        /// The world the server moved the session to, until this end plays in it.
        struct WorldToLoad {
            std::string path;                 ///< The scene file, relative to the project.
            uint64_t    fingerprint = 0;      ///< Of the server's copy (fingerprintWorld).
            uint8_t     generation  = 0;      ///< The number the server gave this world.
            bool        named       = false;
            bool        consumed    = false;  ///< consumeSceneToLoad() has given the path out.
        };

    private:
        /**
         * @brief Note @p why the session ends.
         *
         * @return False, for receive() to return.
         */
        bool end(NetEnd why);

        /// Open to the server once lookUp() has found it, or end the session and return false when it found none or no socket would open.
        bool openOnceFound();

        bool onWelcome();
        bool onRefused();
        bool onSilence();
        bool onPayload(Scene& scene, ResourceManager& resources);
        void onSnapshot(Scene& scene, ResourceManager& resources, Network::BitReader& reader);
        bool onWorld(Network::BitReader& reader);

        /**
         * @brief Undo the answer that this frame has taken and whose replay has not run yet, if there is one.
         *
         * So the picture eases from where the player last saw it, and any answer for that tick runs the ticks since.
         */
        void cancelReplay(Scene& scene);

        /**
         * @brief Log that a payload of the server's did not decode, the first time for each kind.
         *
         * @param kind Its kind, or NetMessage::Count for one that this build does not know.
         * @param what What it was, for the log.
         */
        void tellMalformed(NetMessage kind, const char* what);

        /**
         * @brief Drive the entity that the newest snapshot names, or none.
         *
         * The one before goes back to what the server says of it, and is drawn from its track.
         *
         * @param scene      The world that holds the entity, or gets it.
         * @param slot       The server's slot of the entity, or zero.
         * @param generation SnapshotHeader::driveGeneration.
         * @return Whether it is another one than until now.
         */
        bool drive(Scene& scene, uint32_t slot, uint8_t generation);

        /**
         * @brief Set aside what this end predicts, before a snapshot overwrites it.
         *
         * @param scene     The world before the snapshot is read into it.
         * @param takenFrom Receives each body leased since the last snapshot, which is not saved but eased from where it was drawn.
         */
        void savePredicted(const Scene& scene, std::vector<DrawnFrom>& takenFrom);

        /// The entity that a slot of the server's names here, or none when what it names to the server by now is not made here yet.
        EntityId newest(const Scene& scene, uint32_t slot) const;

        /**
         * @brief Destroy the entities that the newest snapshot ends and this end predicts.
         *
         * The others end at its tick.
         */
        void endPredicted(Scene& scene);

        /**
         * @brief Destroy at once what @p slot named before the newest end of it that waits, if one does.
         *
         * What waits says no more of it.
         */
        void endNow(Scene& scene, uint32_t slot);

        /// Strike out what the first @p count snapshots that wait say of @p slot.
        void strikeOut(uint32_t slot, size_t count);

        /// Record where the newest snapshot puts each entity it describes, for the interpolation.
        void recordPoses(const Scene& scene);

        /**
         * @brief Bring the entities that this end predicts to what the server says of them at the newest tick.
         *
         * @param scene    The world to write into, with the leased bodies at the tick drawn.
         * @param switched Whether this end's own entity is another than before. It is then read from every snapshot that waits.
         * @return Whether the newest snapshot describes this end's own entity.
         */
        bool readPredicted(Scene& scene, bool switched);

        /**
         * @brief Move what the server said of this end's character, and of the bodies it leases, along with the ground that carries the character, to where that was drawn in the answered tick.
         *
         * @param scene  The world with the server's answer read into it.
         * @param header Of the snapshot that has the answer.
         */
        void readFromGround(Scene& scene, const SnapshotHeader& header);

        /// Where what carries this end's character is at @p tick, in the server's ticks, drawn or still to be drawn (groundPose).
        glm::mat4 groundAt(const Scene& scene, double tick) const;

        /// Put what carries this end's character, and who else stands on that, where they are drawn at @p tick, moving as it does from the tick before.
        void placeGround(Scene& scene, double tick);

        /// Put every body whose lease ran out back to what the server says of it at the tick drawn.
        void giveBack(Scene& scene);

        /**
         * @brief Read a snapshot into the world: its ends, the entities it makes, and then their components.
         *
         * What it says of a leased body is set aside (Lease::shown), and its part of this end's own entity was read as it arrived.
         *
         * @param scene The world to write into.
         * @param said  The snapshot, the oldest that waits.
         */
        void show(Scene& scene, const Waiting& said);

        /**
         * @brief Build the prefab that the server spawned at @p root, unless the root already holds an instance or is part of one.
         *
         * @param scene     The world holding the root.
         * @param resources Loads the assets the prefab names.
         * @param root      An entity with a NetSpawn, which is taken off.
         */
        void buildSpawnAt(Scene& scene, ResourceManager& resources, EntityId root);

        /**
         * @brief Build a spawned prefab into its root, and keep what the server already said of the root.
         *
         * @param scene     The world holding the root.
         * @param resources Loads the assets the prefab names.
         * @param root      The entity the server named.
         * @param spawn     The prefab path and pose the server sent. The pose counts only when the root has no Transform.
         */
        void buildInto(Scene& scene, ResourceManager& resources, EntityId root, const NetSpawn& spawn);

        /// Log, once for each file, that this end's copy of a spawned prefab is not the server's.
        void compareFile(const NetSpawn& spawn);

        /**
         * @brief Compare this end's prediction with the server's answer for the same tick.
         *
         * Where they disagree, the ticks after it are queued to run again.
         *
         * @param scene         The world with the snapshot already read into it.
         * @param confirmedTick The newest of this end's ticks that the server has run.
         */
        void reconcile(Scene& scene, uint32_t confirmedTick);

        /**
         * @brief Describe what this end predicts of its own entity besides its pose: the game's predicted types as the wire writes them, how often its body jumped, and its controller's posture (netEncodePosture).
         *
         * @param scene The world it is in.
         * @return A hash, which differs when any of these does.
         */
        uint64_t predictedState(const Scene& scene);

        /**
         * @brief Start a replay's controller from @p then, this end's own at the answered tick.
         *
         * The wire leaves out what the controller remembers between ticks. The server's answer goes over it, and the settings and the capsule stay as they are now.
         *
         * @param now  The controller with the snapshot read into it.
         * @param then As this end had it after the answered tick.
         * @return The controller to run the replay from.
         */
        CharacterController answeredController(
            const CharacterController& now,
            const CharacterController& then
        );

        /**
         * @brief How far the ground under this end's character rises or sinks, at the most, between the moment it is drawn at here and the one the server has it at.
         *
         * How high the character stands goes by that ground, so the two ends can differ by as much with both right.
         *
         * @param scene    The world with the server's answer read into it.
         * @param answered What the answered tick left here.
         * @return In meters. Zero while the server does not have the character standing, and for ground that never moves or that this end predicts too.
         */
        float groundTravel(const Scene& scene, const Outcome& answered) const;

        /// What this end keeps of one of its ticks, or null when that is too long ago or still to come.
        Outcome* outcomeOf(uint32_t tick);

        /// The furthest a right prediction can be from the server's answer, in meters, as the wire rounds both the answer and what a replay started from.
        float rounding() const;

        /**
         * @brief Ease a body from where it was drawn to where it is, unless it is at another place by now (easedMost).
         *
         * @param scene  The world holding it.
         * @param entity A body this end predicts, or has just stopped or started to.
         * @param drawn  Where the player last saw it.
         */
        void correctDraw(const Scene& scene, EntityId entity, const glm::vec3& drawn);

        /**
         * @brief The furthest that @p entity can be corrected and still be the same motion: its own size, and what it moves at its speed in the lag measured now.
         *
         * A thing with no body has no limit.
         */
        float easedMost(const Scene& scene, EntityId entity) const;

        glm::vec3 drawOffsetFor(EntityId entity) const;

        /**
         * @brief Take the tick a snapshot claims, unless it is impossibly far ahead.
         *
         * @param serverTick As in the snapshot's header.
         * @return False when it is too far ahead. The payload has then been refused.
         */
        bool adoptServerTick(uint32_t serverTick);

        /// Ease each newly leased body from where it was drawn to where the server put it, and set it aside for endReplay() to ease it on from there.
        void easeLeased(const Scene& scene, const std::vector<DrawnFrom>& takenFrom);

    private:
        const NetGame& m_game;
        NetNames&      m_names;  ///< What the server's slots name here.

        Network::Guest        m_guest;
        Network::Guest::Event m_event;    ///< Kept so its buffers are reused.
        std::vector<uint8_t>  m_payload;  ///< Kept so its buffer is reused.
        std::vector<uint8_t>  m_encoded;  ///< One component as the wire writes it, kept so its buffer is reused.
        Network::Address      m_server;

        std::future<Network::Address> m_lookup;    ///< Of lookUp(), until receive() takes its answer.
        std::string                   m_lookedUp;  ///< What it looks up.

        PlayerId m_localPlayer = NO_PLAYER;
        EntityId m_localEntity;  ///< As the newest snapshot says. Null before the first of a world, and while this end drives nothing.
        NetEnd   m_ending      = NetEnd::None;

        uint8_t  m_worldGeneration = 0;  ///< Of the world this end has loaded. It equals the server's once both have the same world.
        uint8_t  m_driveGeneration = 0;  ///< Of m_localEntity (SnapshotHeader::driveGeneration).
        uint32_t m_serverTick      = 0;  ///< The newest tick a snapshot carried, in the server's ticks.

        WorldToLoad m_world;

        bool                  m_warnedTickJump = false;  ///< Cleared by the next good tick.
        std::set<std::string> m_toldFiles;               ///< The prefabs that compareFile() has logged.
        uint32_t              m_toldMalformed  = 0;      ///< One bit for each NetMessage that tellMalformed() has logged, as the server decides how often they come.

        Prediction m_prediction;

        uint32_t             m_simulated = 0;  ///< The types that this end simulates on what it predicts, in a mask of the schema's.
        NetInterpolation     m_interpolation;
        std::vector<Waiting> m_waiting;        ///< What the server said of the entities that this end does not predict, until the drawn clock comes to it. Oldest first.
        Waiting              m_arriving;       ///< What the next one is read into, with the buffers of the last one shown.
};

} // namespace Vkm::Engine

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_network/address.h"
#include "vkm_network/bit_stream.h"
#include "vkm_network/guest.h"

#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/entity.h"
#include "net/latency/command_packet.h"
#include "net/latency/interpolation.h"
#include "net/latency/pacing.h"
#include "net/net_role.h"
#include "net/player_id.h"
#include "net/wire/protocol.h"

namespace Vkm::Engine {

class NetNames;
class Scene;
class ResourceManager;
struct NetGame;
struct NetSpawn;

/**
 * @brief The client's half of a NetSession, for one session. It predicts what this end drives, corrects that from the server's snapshots, and draws everything else a little late.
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
         * @brief Make a client that plays @p game. It joins nothing until open().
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
        /// Ask @p server to let this end join. False when no socket would open, which the socket logs.
        bool open(const Network::Address& server);

        /// Move the connection's clocks on by @p seconds of wall time.
        void advance(float seconds) { m_guest.update(seconds); }

        /**
         * @brief Handle what has arrived.
         *
         * @param scene The world a Welcome or a snapshot is applied to.
         * @return False when the session has ended; ending() says why.
         */
        bool receive(Scene& scene);

        /**
         * @brief Build one prefab that the server spawned, the one with the lowest slot. A root that already holds an instance, or is part of one, is left as it is.
         *
         * @param scene     The world holding the root.
         * @param resources Loads the assets the prefab names.
         */
        void buildSpawn(Scene& scene, ResourceManager& resources);

        /// Send the commands the server has not received. Does nothing before the Welcome.
        void send();

        /// Whether this end predicts @p entity: its own entity, or one it leases.
        bool predicts(EntityId entity) const;

        /// See NetSession::lease.
        void lease(const Scene& scene, const std::vector<EntityId>& entities);

        /// Count every lease down by one tick, and give back the bodies whose lease ran out. Does nothing during a replay.
        void ageLeases();

        /// Keep @p command until the server says it ran it.
        void beginTick(const InputCommand& command);

        /// Record where this end's own entity is at the end of @p tick.
        void endTick(const Scene& scene, uint32_t tick);

        void beginReplayTick() { m_prediction.replaying = true; }

        /// Finish the replay, and set how far each predicted body is drawn from where the replay put it.
        void endReplay(const Scene& scene);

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

        /// Whether the server has moved to a world that this end does not play in yet.
        bool awaitingWorld() const { return m_world.named; }

        /**
         * @brief Start to play in the world the server named.
         *
         * @param scene The world just loaded.
         * @return False, after logging why, when it is not the world the server has, or cannot hold this end's entity. The session then ends.
         */
        bool completeWorld(Scene& scene);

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

        /// Why the server refused this end, when ending() is NetEnd::Refused.
        NetRefusal refusal() const { return m_refusal; }

        float roundTrip() const { return m_guest.link().roundTrip; }

        uint16_t localPort() const { return m_guest.localPort(); }

        const std::vector<InputCommand>& replayCommands() const { return m_prediction.replay; }

        bool isReplaying() const { return m_prediction.replaying; }

        float renderDelay() const { return m_interpolation.behindTicks(); }

        /// Whether a snapshot has arrived, so that drawnTick() is a tick of the server's.
        bool drawingServerTicks() const { return m_interpolation.started(); }

        double drawnTick() const { return m_interpolation.renderTick(); }

        float pacing() const { return m_prediction.pacing.scale(); }

    private:
        /// A body this end simulates because its character touches it, and how many more ticks that lasts.
        struct Lease {
            EntityId entity;
            uint32_t ticks = 0;
        };

        /**
         * @brief One entity's predicted state, set aside while a snapshot is read onto the server's last values.
         */
        struct Saved {
            EntityId            entity;
            Transform           transform;
            Rigidbody           body;
            CharacterController controller;
            bool                hasBody       = false;
            bool                hasController = false;
        };

        /**
         * @brief Everything a client keeps to predict and to be corrected, dropped together when the session ends or its world changes.
         */
        struct Prediction {
            std::vector<InputCommand>   commands;           ///< Of consecutive ticks, oldest first: those after the newest tick the server has run, that tick itself, and those before it that the server has not heard.
            std::vector<glm::vec3>      positions;          ///< Where the tick of each command left this end's own entity.
            float                       error     = 0.0f;   ///< At the last comparison with the server's answer, in meters.
            std::vector<InputCommand>   replay;             ///< The commands a replay is running again.
            bool                        replaying = false;
            bool                        corrected = false;  ///< That the server's answer was taken over a prediction, until endReplay().

            uint32_t                    heard = 0;  ///< The newest command tick the server says has arrived.

            NetPacing                   pacing;

            std::vector<Lease>          leases;    ///< The bodies this end predicts besides its own entity.
            std::vector<EntityId>       acquired;  ///< Leased since the last snapshot. The next one eases each from where it was drawn.
            std::vector<EntityId>       released;  ///< Their lease ran out since the last frame. They slide back to their track.

            std::vector<Saved>          saved;
            std::vector<DrawCorrection> corrections;

            bool warnedNoReplay = false;  ///< That the round trip is too long for a replay. Cleared when an answer can be compared again.

            void clear() { *this = Prediction{}; }

            /// Drop the @p count oldest commands.
            void drop(size_t count);
        };

        /// Where a body this end has just leased was last drawn, read before the snapshot overwrites it.
        struct DrawnFrom {
            EntityId  entity;
            glm::vec3 drawn{0.0f};
        };

        /// The world the server moved the session to, until this end plays in it.
        struct WorldToLoad {
            std::string path;                 ///< The scene file, relative to the project.
            uint64_t    fingerprint = 0;      ///< Of the server's copy (fingerprintWorld).
            uint32_t    slot        = 0;      ///< The server's slot of the entity this end drives in it.
            uint8_t     generation  = 0;      ///< The number the server gave this world.
            bool        named       = false;
            bool        consumed    = false;  ///< consumeSceneToLoad() has given the path out.
        };

    private:
        /// Note @p why the session ends. Returns false, for receive() to return.
        bool end(NetEnd why);

        bool onWelcome(Scene& scene);
        bool onRefused();
        bool onPayload(Scene& scene);
        void onSnapshot(Scene& scene, Network::BitReader& reader);
        bool onWorld(Network::BitReader& reader);

        /**
         * @brief Make this end drive the entity that the server's @p slot names.
         *
         * @param scene The world that holds the entity.
         * @param slot  The server's slot for this end's entity.
         * @return False, after logging why, when that slot can have no entity here. The session then ends.
         */
        bool claimLocalEntity(Scene& scene, uint32_t slot);

        /**
         * @brief Set aside what this end predicts, before a snapshot overwrites it.
         *
         * @param scene     The world before the snapshot is read into it.
         * @param takenFrom Receives each body leased since the last snapshot, which is not saved but eased from where it was drawn.
         */
        void savePredicted(Scene& scene, std::vector<DrawnFrom>& takenFrom);

        /**
         * @brief Build a spawned prefab into its root, and keep what the server already said of the root.
         *
         * @param scene     The world holding the root.
         * @param resources Loads the assets the prefab names.
         * @param root      The entity the server named.
         * @param spawn     The prefab path and pose the server sent. The pose counts only when the root has no Transform.
         */
        void buildInto(Scene& scene, ResourceManager& resources, EntityId root, const NetSpawn& spawn);

        /**
         * @brief Compare this end's prediction with the server's answer for the same tick. Where they disagree, the ticks after it are queued to run again.
         *
         * @param scene         The world with the snapshot already read into it.
         * @param confirmedTick The newest of this end's ticks that the server has run.
         */
        void reconcile(Scene& scene, uint32_t confirmedTick);

        /**
         * @brief Put back what this end predicted, over what the snapshot wrote. An entity that is gone is skipped.
         *
         * @param scene The world the snapshot was read into.
         */
        void restoreSaved(Scene& scene);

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

        /// The furthest that @p entity can be corrected and still be the same motion: its own size, and what it moves at its speed in the lag measured now. A thing with no body has no limit.
        float easedMost(const Scene& scene, EntityId entity) const;

        glm::vec3 drawOffsetFor(EntityId entity) const;

        /**
         * @brief Take the tick a snapshot claims, unless it is impossibly far ahead.
         *
         * @param serverTick As in the snapshot's header.
         * @return False when it is too far ahead. The payload has then been refused.
         */
        bool adoptServerTick(uint32_t serverTick);

        /// Record where the snapshot of @p serverTick put each entity it described, for the interpolation.
        void recordTouched(const Scene& scene, uint32_t serverTick);

        /// Ease each newly leased body from where it was drawn to where the server put it.
        void easeLeased(const Scene& scene, const std::vector<DrawnFrom>& takenFrom);

    private:
        const NetGame& m_game;
        NetNames&      m_names;  ///< What the server's slots name here.

        Network::Guest        m_guest;
        Network::Guest::Event m_event;    ///< Kept so its buffers are reused.
        std::vector<uint8_t>  m_payload;  ///< Kept so its buffer is reused.
        Network::Address      m_server;

        PlayerId   m_localPlayer = NO_PLAYER;
        EntityId   m_localEntity;
        NetEnd     m_ending      = NetEnd::None;
        NetRefusal m_refusal     = NetRefusal::Mismatch;

        uint8_t  m_worldGeneration = 0;  ///< Of the world this end has loaded. It equals the server's once both have the same world.
        uint32_t m_serverTick      = 0;  ///< The newest tick a snapshot carried, in the server's ticks.

        WorldToLoad m_world;

        bool m_warnedTickJump  = false;  ///< Cleared by the next good tick.
        bool m_toldBadSnapshot = false;  ///< Logged once, as the server decides how often they come.

        Prediction m_prediction;

        NetInterpolation      m_interpolation;
        std::vector<EntityId> m_touched;
        std::vector<EntityId> m_lost;
};

} // namespace Vkm::Engine

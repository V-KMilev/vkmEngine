#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "base/container/type_values.h"
#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/input_map.h"
#include "net/net_events.h"
#include "net/net_session.h"

namespace Vkm::Engine {

/**
 * @brief The session's Clock, with what a game may use.
 */
class GameClock {
    public:
        explicit GameClock(Clock& clock) : m_clock(clock) {}
        ~GameClock() = default;

        GameClock(const GameClock& other) = default;
        GameClock& operator=(const GameClock& other) = delete;

        GameClock(GameClock && other) = default;
        GameClock& operator=(GameClock && other) = delete;

    public:
        /**
         * @brief Pause or resume the game's own time.
         *
         * The pauses of the host and of a menu are separate.
         */
        void setPaused(bool paused) { m_clock.setGamePaused(paused); }

        /// @copydoc Clock::setTimeScale
        void setTimeScale(float scale) { m_clock.setTimeScale(scale); }

        /// @copydoc Clock::requestStep
        void requestStep(int steps = 1) { m_clock.requestStep(steps); }

        /// Whether the game has paused its own time with setPaused().
        bool isPaused() const { return m_clock.isGamePaused(); }

        /// @copydoc Clock::isStopped
        bool isStopped() const { return m_clock.isStopped(); }

        /// @copydoc Clock::deltaTime
        float deltaTime() const { return m_clock.deltaTime(); }

        /// @copydoc Clock::simDelta
        float simDelta() const { return m_clock.simDelta(); }

        float fixedStep() const { return m_clock.fixedStep(); }

        /// @copydoc Clock::secondsPastTick
        float secondsPastTick() const { return m_clock.secondsPastTick(); }

        /// @copydoc Clock::frameRate
        float frameRate() const { return m_clock.frameRate(); }

        /// @copydoc Clock::frameTime
        float frameTime() const { return m_clock.frameTime(); }

        float timeScale() const { return m_clock.timeScale(); }

        /// @copydoc Clock::tick
        uint32_t tick() const { return m_clock.tick(); }

    private:
        Clock& m_clock;
};

/**
 * @brief The session's input and the cursor's mode, with what a game may use.
 */
class GameInput {
    public:
        GameInput(InputMap& input, CursorAsks& cursor) : m_input(input), m_cursor(cursor) {}
        ~GameInput() = default;

        GameInput(const GameInput& other) = default;
        GameInput& operator=(const GameInput& other) = delete;

        GameInput(GameInput && other) = default;
        GameInput& operator=(GameInput && other) = delete;

    public:
        /// @copydoc InputMap::rebind
        void rebind(std::string_view action, std::vector<InputBinding> bindings) {
            m_input.rebind(action, std::move(bindings));
        }

        /// @copydoc InputMap::rebindOnNextPress
        void rebindOnNextPress(std::string_view action, float scale = 1.0f) {
            m_input.rebindOnNextPress(action, scale);
        }

        /// @copydoc InputMap::rebinding
        bool rebinding(std::string_view action, float scale = 1.0f) const {
            return m_input.rebinding(action, scale);
        }

        /// @copydoc InputMap::resetBindings
        void resetBindings() { m_input.resetBindings(); }

        /// @copydoc InputMap::setPayload
        bool setPayload(const uint8_t* bytes, size_t size) { return m_input.setPayload(bytes, size); }

        /// @copydoc InputMap::keyName
        std::string keyName(std::string_view action, float scale = 1.0f) const {
            return m_input.keyName(action, scale);
        }

        /// @copydoc InputMap::bindings
        const std::vector<InputBinding>& bindings(std::string_view action) const {
            return m_input.bindings(action);
        }

        /// @copydoc InputMap::held(const InputCommand&, std::string_view) const
        bool held(const InputCommand& command, std::string_view action) const {
            return m_input.held(command, action);
        }

        /// @copydoc InputMap::pressed(const InputCommand&, std::string_view) const
        bool pressed(const InputCommand& command, std::string_view action) const {
            return m_input.pressed(command, action);
        }

        /// @copydoc InputMap::released(const InputCommand&, std::string_view) const
        bool released(const InputCommand& command, std::string_view action) const {
            return m_input.released(command, action);
        }

        /// @copydoc InputMap::axis(const InputCommand&, std::string_view) const
        float axis(const InputCommand& command, std::string_view action) const {
            return m_input.axis(command, action);
        }

        /// @copydoc InputMap::pointerOverUI
        bool pointerOverUI() const { return m_input.pointerOverUI(); }

        /// @copydoc InputMap::pointer
        const glm::vec2& pointer() const { return m_input.pointer(); }

        /// @copydoc InputMap::pointerDelta
        const glm::vec2& pointerDelta() const { return m_input.pointerDelta(); }

        /// @copydoc InputMap::wheel
        float wheel() const { return m_input.wheel(); }

        /// @copydoc InputMap::uiWheel
        float uiWheel() const { return m_input.uiWheel(); }

        /// @copydoc InputMap::text
        std::u32string_view text() const { return m_input.text(); }

        /// @copydoc InputMap::typed
        bool typed(Platform::Key key) const { return m_input.typed(key); }

        /// @copydoc InputMap::command
        const InputCommand& command() const { return m_input.command(); }

        /**
         * @brief Set the cursor's mode for the time in which the game has the view.
         *
         * A menu that pauses the game frees the cursor.
         */
        void setCursorMode(Platform::CursorMode mode) { m_cursor.game = mode; }

    private:
        InputMap&   m_input;
        CursorAsks& m_cursor;
};

/**
 * @brief The network session, with what a game may use.
 *
 * To create an entity on every client, use BehaviorBase::instantiateShared.
 */
class GameNet {
    public:
        GameNet(NetSession& net, Scene& scene) : m_net(net), m_scene(scene) {}
        ~GameNet() = default;

        GameNet(const GameNet& other) = default;
        GameNet& operator=(const GameNet& other) = delete;

        GameNet(GameNet && other) = default;
        GameNet& operator=(GameNet && other) = delete;

    public:
        /// @copydoc NetSession::connect(const std::string&, uint16_t)
        bool connect(const std::string& address, uint16_t defaultPort) { return m_net.connect(address, defaultPort); }

        /// @copydoc NetSession::host
        bool host(uint16_t port) { return m_net.host(port); }

        /// @copydoc NetSession::close
        void close() { m_net.close(); }

        /**
         * @brief Send the server something that must arrive, such as a move or a choice in a lobby.
         *
         * It arrives once and in order, as a PlayerMessageEvent, unless the session ends while it is on its way. Offline it comes back to this end.
         *
         * A repeated tick sends nothing.
         *
         * An EntityId in it arrives as the server's own entity, or as none when only this end has it (NetSession::slotOf).
         *
         * @tparam T A reflected struct. It is sent field by field, as a component is, in up to Network::MAX_MESSAGE_BYTES.
         * @param message The server reads it with PlayerMessageEvent::as().
         * @return False when nothing is sent: in a repeated tick, on a server or a disconnected end, for one that is too large, or while too many messages are not acknowledged.
         */
        template<typename T>
        bool send(const T& message) {
            if (isReplaying()) return false;  // The tick sent it when it ran live.
            auto bySlot = [this](EntityId named) { return m_net.slotOf(m_scene, named); };
            const std::vector<uint8_t> bytes = Detail::encodeMessage(message, EntityNamer(bySlot));
            return m_net.sendMessage(bytes.data(), bytes.size());
        }

        /**
         * @brief Put every other player back to where @p shooter saw them, to judge a shot (NetSession::Rewind).
         *
         * Offline and on a client it does nothing.
         *
         * @param shooter Its player does not move.
         * @return Keeps the players back as long as it exists.
         */
        NetSession::Rewind rewind(EntityId shooter) { return NetSession::Rewind(m_net, m_scene, shooter); }

        NetRole role() const { return m_net.role(); }

        bool isOffline() const { return m_net.isOffline(); }

        /// @copydoc NetSession::isDisconnected
        bool isDisconnected() const { return m_net.isDisconnected(); }

        /// @copydoc NetSession::isPlaying
        bool isPlaying() const { return m_net.isPlaying(); }

        /// @copydoc NetSession::ending
        NetEnd ending() const { return m_net.ending(); }

        /// @copydoc NetSession::refusal
        NetRefusal refusal() const { return m_net.refusal(); }

        /// @copydoc NetSession::localPlayer
        PlayerId localPlayer() const { return m_net.localPlayer(); }

        /// @copydoc NetSession::localEntity
        EntityId localEntity() const { return m_net.localEntity(); }

        /**
         * @brief The round trip to the server, in seconds.
         *
         * Zero on a server or offline.
         */
        float roundTrip() const { return m_net.link().roundTrip; }

        /// @copydoc NetSession::playerCount
        size_t playerCount() const { return m_net.playerCount(); }

        /// Whether this end decides what happens to an entity (NetSession::simulates).
        bool simulates(EntityId entity) const { return m_net.simulates(m_scene, entity); }

        /// @copydoc NetSession::isMine
        bool isMine(EntityId entity) const { return m_net.isMine(entity); }

        /// @copydoc NetSession::letDrive
        bool letDrive(PlayerId player, EntityId entity) { return m_net.letDrive(player, entity); }

        /// @copydoc NetSession::commandFor
        const InputCommand& commandFor(EntityId entity) const { return m_net.commandFor(entity); }

        /// @copydoc NetSession::isReplaying
        bool isReplaying() const { return m_net.isReplaying(); }

        /// @copydoc NetSession::renderDelay
        float renderDelay() const { return m_net.renderDelay(); }

        /// @copydoc NetSession::describe
        std::string describe() const { return m_net.describe(); }

    private:
        NetSession& m_net;
        Scene&      m_scene;
};

/**
 * @brief What a game's vkmSetupNetwork may use of the network session: say what a joining player is given, and build it on every end.
 */
class GamePlayers {
    public:
        GamePlayers(NetSession& net, TypeValues& carried) : m_net(net), m_carried(carried) {}
        ~GamePlayers() = default;

        GamePlayers(const GamePlayers& other) = default;
        GamePlayers& operator=(const GamePlayers& other) = delete;

        GamePlayers(GamePlayers && other) = default;
        GamePlayers& operator=(GamePlayers && other) = delete;

    public:
        /**
         * @brief Set what the game does when a player joins, and when one leaves.
         *
         * @param spawn   Gives the player the entity to drive (NetSession::SpawnPlayer).
         * @param despawn Undoes it. Without one, the entity the player drives by then is destroyed.
         */
        void onSpawn(NetSession::SpawnPlayer spawn, NetSession::DespawnPlayer despawn = {}) {
            m_net.onSpawn(std::move(spawn), std::move(despawn));
        }

        /// @copydoc NetSession::spawn
        EntityId instantiateShared(
            Scene& scene,
            ResourceManager& resources,
            const std::string& prefab,
            const Transform& at
        ) {
            return m_net.spawn(scene, resources, prefab, at);
        }

        /// @copydoc NetSession::isDriven
        bool isDriven(EntityId entity) const { return m_net.isDriven(entity); }

        /// What the game carries from world to world, the same T as BehaviorBase::carried gives, for a spawn callback.
        template<typename T>
        T& carried() { return m_carried.value<T>(); }

    private:
        NetSession& m_net;
        TypeValues& m_carried;
};

} // namespace Vkm::Engine

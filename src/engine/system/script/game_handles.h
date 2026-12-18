#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/input_map.h"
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
        /// Pause or resume the game's own time. The pauses of the host and of a menu are separate.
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

        /// @copydoc Clock::fixedAlpha
        float fixedAlpha() const { return m_clock.fixedAlpha(); }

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

        /// @copydoc InputMap::resetBindings
        void resetBindings() { m_input.resetBindings(); }

        /// @copydoc InputMap::setPayload
        bool setPayload(const uint8_t* bytes, size_t size) { return m_input.setPayload(bytes, size); }

        /// @copydoc InputMap::keyName
        std::string keyName(std::string_view action) const { return m_input.keyName(action); }

        /// @copydoc InputMap::bindings
        const std::vector<InputBinding>& bindings(std::string_view action) const {
            return m_input.bindings(action);
        }

        /// @copydoc InputMap::held(std::string_view) const
        bool held(std::string_view action) const { return m_input.held(action); }

        /// @copydoc InputMap::pressed(std::string_view) const
        bool pressed(std::string_view action) const { return m_input.pressed(action); }

        /// @copydoc InputMap::released(std::string_view) const
        bool released(std::string_view action) const { return m_input.released(action); }

        /// @copydoc InputMap::axis(std::string_view) const
        float axis(std::string_view action) const { return m_input.axis(action); }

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

        /// @copydoc InputMap::struck
        const std::optional<InputBinding>& struck() const { return m_input.struck(); }

        /// @copydoc InputMap::command
        const InputCommand& command() const { return m_input.command(); }

        /// Set the cursor's mode for the time in which the game has the view. A menu that pauses the game frees the cursor.
        void setCursorMode(Platform::CursorMode mode) { m_cursor.game = mode; }

    private:
        InputMap&   m_input;
        CursorAsks& m_cursor;
};

/**
 * @brief The network session, with what a game may use. To create an entity on every client, use BehaviorBase::instantiateShared.
 */
class GameNet {
    public:
        explicit GameNet(NetSession& net) : m_net(net) {}
        ~GameNet() = default;

        GameNet(const GameNet& other) = default;
        GameNet& operator=(const GameNet& other) = delete;

        GameNet(GameNet && other) = default;
        GameNet& operator=(GameNet && other) = delete;

    public:
        /// @copydoc NetSession::connect
        bool connect(const Network::Address& server) { return m_net.connect(server); }

        /// @copydoc NetSession::close
        void close() { m_net.close(); }

        /// @copydoc NetSession::sendMessage
        bool sendMessage(const uint8_t* bytes, size_t size) { return m_net.sendMessage(bytes, size); }

        /// @copydoc NetSession::lease
        void lease(const Scene& scene, const std::vector<EntityId>& entities) {
            m_net.lease(scene, entities);
        }

        /**
         * @brief Put every other player back to where @p shooter saw them, to judge a shot (NetSession::Rewind). Offline and on a client it does nothing.
         *
         * @param scene   The scene to rewind.
         * @param shooter Its player does not move.
         * @return Keeps the players back as long as it exists.
         */
        NetSession::Rewind rewind(Scene& scene, EntityId shooter) {
            return NetSession::Rewind(m_net, scene, shooter);
        }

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

        /// @copydoc NetSession::roundTrip
        float roundTrip() const { return m_net.roundTrip(); }

        /// @copydoc NetSession::playerCount
        size_t playerCount() const { return m_net.playerCount(); }

        /// @copydoc NetSession::simulates
        bool simulates(const Scene& scene, EntityId entity) const { return m_net.simulates(scene, entity); }

        /// @copydoc NetSession::isMine
        bool isMine(EntityId entity) const { return m_net.isMine(entity); }

        /// @copydoc NetSession::isDriven
        bool isDriven(EntityId entity) const { return m_net.isDriven(entity); }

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
};

/**
 * @brief What a game's vkmSetupNetwork may use of the network session: say what a joining player is given, and build it on every end.
 */
class GamePlayers {
    public:
        explicit GamePlayers(NetSession& net) : m_net(net) {}
        ~GamePlayers() = default;

        GamePlayers(const GamePlayers& other) = default;
        GamePlayers& operator=(const GamePlayers& other) = delete;

        GamePlayers(GamePlayers && other) = default;
        GamePlayers& operator=(GamePlayers && other) = delete;

    public:
        /// @copydoc NetSession::onSpawn
        void onSpawn(NetSession::SpawnPlayer spawn, NetSession::DespawnPlayer despawn) {
            m_net.onSpawn(std::move(spawn), std::move(despawn));
        }

        /// @copydoc NetSession::spawn
        EntityId spawn(Scene& scene, ResourceManager& resources, const std::string& prefab, const Transform& at) {
            return m_net.spawn(scene, resources, prefab, at);
        }

    private:
        NetSession& m_net;
};

} // namespace Vkm::Engine

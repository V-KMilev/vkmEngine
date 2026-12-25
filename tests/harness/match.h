#pragma once

// A networked game in one process, with the server and the client a Game each.

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "vkm_platform/input/input_state.h"

#include "core/input_map.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/scene.h"
#include "net/net_session.h"
#include "net/wire/codecs.h"
#include "resource/resource_manager.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/lockstep.h"

namespace Vkm::Test {

constexpr uint32_t TICK_RATE = 60;

constexpr float WALK_SPEED = 4.0f;  ///< Of a Walker whose axis is at one, in meters a second.

constexpr float PARTIAL = 0.3f;  ///< The axis of a key that stands for a stick pushed part of the way.

/**
 * @brief A player's character, moved by the Move actions and Jump.
 */
class Walker : public Engine::Behavior<Walker> {
    public:
        void onFixedUpdate(float) override {
            if (!isSimulated()) return;
            if (isReplaying()) ++replayed;
            // A client runs a press again in its replays, so only the server's are counted.
            if (!isMine() && pressed("Jump")) ++serverPresses;
            Engine::CharacterController& walker = get<Engine::CharacterController>();
            walker.moveInput     = glm::vec3(axis("Move/Right"), 0.0f, -axis("Move/Forward")) * WALK_SPEED;
            walker.jumpRequested = pressed("Jump");
        }

        static inline int serverPresses = 0;  ///< Jump presses that the server ran, for any character.
        static inline int replayed      = 0;  ///< Ticks that a client ran again.
};

/// Bind the keys that every end of a test game uses.
inline void bindKeys(Engine::InputMap& input) {
    input.setActions({
        {"Move/Forward", {Engine::InputBinding::key(Platform::Key::W), Engine::InputBinding::key(Platform::Key::S, -1.0f)}},
        {"Move/Right", {
            Engine::InputBinding::key(Platform::Key::D),
            Engine::InputBinding::key(Platform::Key::A, -1.0f),
            Engine::InputBinding::key(Platform::Key::E, PARTIAL)
        }},
        {"Jump", {Engine::InputBinding::key(Platform::Key::Space)}},
    });
}

/// Add a standing character with a Walker at @p at.
inline Engine::EntityId addWalker(Engine::Scene& scene, const glm::vec3& at) {
    const Engine::EntityId id = addBody(scene, at + glm::vec3(0.0f, 0.9f, 0.0f), capsule(0.3f, 0.6f));
    bodyOf(scene, id).mass = 70.0f;
    scene.add(id, Engine::CharacterController{});
    Engine::addBehavior<Walker>(scene, id);
    return id;
}

/**
 * @brief A server and a client in the same world: a floor, a row of crates, a character for each of the first two players, and what a test furnishes it with.
 *
 * Every end closes its session when its run ends, so a test reads a session in its last frame.
 */
struct Match {
    /// Adds to a world what each end holds the same.
    using Furnish = std::function<void(Engine::Scene&)>;

    Game                          server;                  ///< Set up as vkm_server is (Shows::Nothing).
    Game                          client;
    Game                          second;                  ///< Used by playTwo() only.
    std::vector<Engine::EntityId> crates;                  ///< The server's. The clients have them in the same slots.
    std::vector<Engine::EntityId> walkers;                 ///< The server's, in the same slots on the clients. The first player's is at x = -2, the second's at x = -4.
    uint16_t                      port       = 0;          ///< The port the server serves on.
    uint32_t                      clientTick = TICK_RATE;  ///< The tick rate the client says it has.
    bool                          joined     = false;      ///< Whether play() has joined the client.
    int                           ticks      = 1;          ///< Ticks that every end runs in a frame.
    Furnish                       furnish;                 ///< What every end's world holds besides; null for nothing.

    /// Build the world as every end loads it.
    void lay(Game& game, uint64_t fingerprint) {
        Engine::Scene& scene = game.scene();
        addFloor(scene);
        crates.clear();
        for (int i = 0; i < 3; ++i) crates.push_back(addCrate(scene, {2.0f + 1.5f * i, 0.5f, -4.0f}));
        walkers = {addWalker(scene, {-2.0f, 0.0f, 0.0f}), addWalker(scene, {-4.0f, 0.0f, 0.0f})};
        if (furnish) furnish(scene);
        bindKeys(game.engine().input());
        game.engine().net().setWorld(fingerprint, scene);
    }

    /**
     * @brief A match whose client may hold another world, or say another tick rate.
     *
     * @param clientFingerprint The fingerprint of the client's world. The server's is 1.
     * @param clientTickRate    The rate the client joins with.
     * @param tickRate          The rate every end runs at.
     * @param extra             What every end's world holds besides (furnish).
     */
    explicit Match(
        uint64_t clientFingerprint = 1,
        uint32_t clientTickRate = TICK_RATE,
        uint32_t tickRate = TICK_RATE,
        Furnish extra = {}
    )
        : server(tickRate, App::Shows::Nothing)
        , client(tickRate)
        , second(tickRate)
        , furnish(std::move(extra))
    {
        Engine::registerEngineNetTypes();
        lay(server, 1);
        lay(client, clientFingerprint);
        lay(second, 1);
        Engine::NetSession& net = server.engine().net();
        net.onSpawn(
            [this, &net](Engine::Scene&, Engine::ResourceManager&, Engine::PlayerId) {
                for (const Engine::EntityId walker : walkers) {
                    if (!net.isDriven(walker)) return walker;
                }
                return Engine::EntityId{};
            },
            [](Engine::Scene&, Engine::ResourceManager&, Engine::PlayerId, Engine::EntityId) {}
        );
        REQUIRE(server.serve(0, 4, tickRate));
        port       = net.localPort();
        clientTick = clientTickRate;
    }

    /// A match whose every end also holds what @p extra adds to its world.
    explicit Match(Furnish extra) : Match(1, TICK_RATE, TICK_RATE, std::move(extra)) {}

    /// Join unless @p join is false, directly or through @p relay, and run @p frames frames.
    void play(
        int frames,
        const std::function<void(int)>& each = {},
        Relay* relay = nullptr,
        bool join = true
    ) {
        playUntil(frames, [&](int frame) {
            if (each) each(frame);
            return false;
        }, relay, join);
    }

    /**
     * @brief Join as play() does, and run frames until @p done returns true, at most @p most.
     *
     * @return The frame it did, or -1 (runLockstepUntil).
     */
    int playUntil(
        int most,
        const std::function<bool(int)>& done,
        Relay* relay = nullptr,
        bool join = true
    ) {
        if (join && !joined) {
            REQUIRE(client.join(relay ? relay->address() : loopback(port), clientTick));
            joined = true;
        }
        return runLockstepUntil({&server, &client}, most, done, relay, ticks);
    }

    /// Join the first client now and the second at frame @p secondJoins, and run @p frames frames of all three.
    void playTwo(int frames, const std::function<void(int)>& each, int secondJoins = 0) {
        REQUIRE(client.join(loopback(port), clientTick));
        joined = true;
        runLockstep({&server, &client, &second}, frames, [&](int frame) {
            if (frame == secondJoins) REQUIRE(second.join(loopback(port), TICK_RATE));
            if (each) each(frame);
        });
    }

    /// Press @p key on the client and keep it down, or release it.
    void hold(Platform::Key key, bool down = true, Game* on = nullptr) {
        (on ? on : &client)->engine().device().setKey(key, down);
    }

    Engine::NetSession& serverNet() { return server.engine().net(); }
    Engine::NetSession& clientNet() { return client.engine().net(); }
};

} // namespace Vkm::Test

VKM_BEHAVIOR(::Vkm::Test::Walker)
VKM_REFLECT_END()

#pragma once

// Paintball in one process and in step: a server and its players, each an engine of its own.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "ecs/entity.h"

#include "harness/example.h"
#include "harness/game.h"

#include "play/ground.h"
#include "play/paintball_types.h"
#include "play/seat.h"

namespace Vkm::Test {

/**
 * @brief A server of Paintball, and players who wait behind their main menus until they join.
 */
class Yard {
    public:
        /// A test's next step, called once a frame until it returns true.
        using Step = std::function<bool()>;

        /// Set up the server of @p example and @p players players, as vkm_server and vkm_runtime do.
        Yard(Example& example, size_t players);
        ~Yard();

        Yard(const Yard& other) = delete;
        Yard& operator=(const Yard& other) = delete;

        Yard(Yard && other) = delete;
        Yard& operator=(Yard && other) = delete;

    public:
        /**
         * @brief Run every end in step until each of @p steps is done, one after another.
         *
         * It can be called once. The test fails when the steps take longer than @p most seconds.
         *
         * @param most  In seconds of the game.
         * @param steps What is waited for.
         * @param each  Called after every frame, before the step.
         */
        void play(float most, const std::vector<Step>& steps, const std::function<void()>& each);

        /// Join @p which to the server.
        void join(size_t which);

        size_t players() const { return m_players.size(); }

        Seat& player(size_t which) { return *m_players[which]; }

        /// The server's world.
        Engine::Scene& scene() { return m_server.scene(); }

        /// The world's time at the server, in seconds.
        double now();

        /// The server's round; null until the first tick of its world.
        const Paintball::Round* round();

        /// The server's Match, whose fields are the game's rules.
        const Paintball::Match& rules() { return matchOf(m_server); }

        /// The ground of the yard, felt out at the first call, which needs a frame to have run.
        const Ground& ground();

        /// The entity of @p which at the server; null while it plays no game there.
        Engine::EntityId seated(size_t which);

        /// What the server has of @p which, who is seated.
        const Paintball::Player& standing(size_t which);

    public:
        std::function<void(Paintball::Match&)> shorten;  ///< Changes the rules of each new world, at every end.

    private:
        static Paintball::Match& matchOf(Game& end);

        void shortenNewWorlds();

    private:
        Game                               m_server;
        std::vector<std::unique_ptr<Seat>> m_players;
        std::vector<uint64_t>              m_worlds;    ///< The Scene::epoch of each end's world whose rules are changed, the server's first.
        std::optional<Ground>              m_ground;
        uint32_t                           m_tickRate;
};

} // namespace Vkm::Test

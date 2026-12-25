#pragma once

// The whole engine in a test, as a game runs it; a test of one system takes a World (harness/world.h).

#include <cstdint>
#include <functional>

#include "engine_app.h"
#include "engine.h"

namespace Vkm::Network {
struct Address;
}

namespace Vkm::Test {

/**
 * @brief A headless engine with the standard systems, whose clock the test drives.
 *
 * Each frame runs exactly the ticks that were asked for and waits for the collider builds, so a run is the same on any machine. With a collider on a mesh from a file, call awaitAsyncLoads first. Engine::run can be called only once, so a Game runs once.
 */
class Game {
    public:
        /**
         * @brief An engine with the systems of a host that shows @p shows.
         *
         * @param tickRate The world's ticks a second.
         * @param shows    Shows::Nothing sets it up as a server is.
         */
        explicit Game(uint32_t tickRate = 60, App::Shows shows = App::Shows::Offscreen);
        ~Game();

        Game(const Game& other) = delete;
        Game& operator=(const Game& other) = delete;

        Game(Game && other) = delete;
        Game& operator=(Game && other) = delete;

    public:
        /**
         * @brief Run @p frames frames of @p steps ticks each.
         *
         * @param frames How many frames to run.
         * @param each   Called at the end of every frame with the frame's number, counted from 1.
         * @param steps  Ticks in each frame. With 0, the world stands still.
         */
        void run(int frames, const std::function<void(int frame)>& each = {}, int steps = 1);

        /**
         * @brief Run frames as run() does, until @p done returns true.
         *
         * @param most  The most frames to run.
         * @param done  Called as run() calls its `each`. It returns true to stop.
         * @param steps Ticks in each frame, as for run().
         * @return The number of the frame in which @p done returned true, or -1 when it never did.
         */
        int runUntil(int most, const std::function<bool(int frame)>& done, int steps = 1);

        Engine::Scene&           scene()     { return m_engine.scene(); }
        Engine::ResourceManager& resources() { return m_engine.resources(); }
        Engine::Clock&           clock()     { return m_engine.clock(); }
        Engine::EventBus&        events()    { return m_engine.events(); }

        /// Closes the session, and gives it @p project to play with the actions that the engine has now.
        void giveGame(const Engine::Project& project);

        /// Serves the engine's project on @p port at @p tickRate, as vkm_server does.
        bool serve(uint16_t port, uint32_t maxPlayers, uint32_t tickRate);

        /// Joins the game at @p server with the engine's project at @p tickRate, as vkm_runtime does.
        bool join(const Network::Address& server, uint32_t tickRate);

        Engine::Engine&  engine()  { return m_engine; }
        App::AppSystems& systems() { return m_systems; }

    private:
        Engine::Engine  m_engine;
        App::AppSystems m_systems;  ///< What setupEngineApp registered.
};

} // namespace Vkm::Test

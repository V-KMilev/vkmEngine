#pragma once

// Two ways to run the engine in a test: Game (harness/game.h) is a whole headless Engine, and World is only the session's services.

#include <limits>
#include <memory>

#include "core/frame_context.h"

namespace Vkm::Engine {
struct Services;
class System;
}

namespace Vkm::Test {

/**
 * @brief The session's services and a FrameContext over them, for a test of one system.
 *
 * Its window is never opened.
 *
 * A World is the FrameContext a system is given, so a test reaches each service by its name there and passes the World where a system takes its frame.
 */
class World : public Engine::FrameContext {
    public:
        World();
        ~World();

        World(const World& other) = delete;
        World& operator=(const World& other) = delete;

        World(World && other) = delete;
        World& operator=(World && other) = delete;

    public:
        /**
         * @brief Runs @p system's fixedUpdate @p ticks times.
         *
         * Events are flushed before each tick and after the last.
         */
        void tick(Engine::System& system, int ticks = 1);

    private:
        explicit World(std::unique_ptr<Engine::Services> services);

    private:
        std::unique_ptr<Engine::Services> m_services;  ///< What the context refers to.
};

/**
 * @brief Begin @p frame's work as the engine does at each frame's start.
 *
 * A test that runs a lane, as a SceneChange under a cover does, calls it once a frame.
 *
 * @param frame   The frame whose work begins.
 * @param refresh The refresh its work is given; 0 takes FrameWork::DEFAULT_REFRESH.
 */
void beginWork(Engine::FrameContext& frame, float refresh = 0.0f);

/**
 * @brief A refresh so short that a frame's work has time for one piece only.
 *
 * Every other job then runs only the smallest pieces (FrameWork::PROGRESS_FRAMES).
 */
constexpr float NO_TIME_REFRESH = std::numeric_limits<float>::min();

/**
 * @brief Start the builds that @p scene's colliders need and wait for them.
 *
 * A mesh that is still being decoded is not waited for.
 *
 * @param scene     The scene with the colliders.
 * @param resources The meshes and terrains the colliders are made of.
 */
void awaitColliders(Engine::Scene& scene, const Engine::ResourceManager& resources);

} // namespace Vkm::Test

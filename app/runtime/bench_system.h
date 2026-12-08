#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <glm/vec3.hpp>
#include <nlohmann/json_fwd.hpp>

#include "core/frame_work.h"
#include "core/graphics.h"
#include "core/system.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"

namespace Vkm::Engine {
class Scene;
}

namespace Vkm::App {

/**
 * @brief A position for the camera, and the point it looks at.
 */
struct BenchKey {
    glm::vec3 position{0.0f};
    glm::vec3 lookAt{0.0f};
};

/**
 * @brief A view to measure: the camera stands still in one place, or goes round a path.
 */
struct BenchView {
    std::string              name;
    std::string              scene;              ///< Relative to the project's root. Empty for the entry scene.
    std::optional<glm::vec3> position;           ///< Without a position or a path, the game's own camera is used, where it was when the world came.
    glm::vec3                lookAt{0.0f};
    std::optional<float>     sunElevation;       ///< In degrees. Empty for the sun of the scene.
    std::vector<BenchKey>    path;               ///< The camera goes from each point to the next, and from the last back to the first.
    float                    lapSeconds = 0.0f;  ///< For one round of the path. Each part between two points takes the same time.
};

/**
 * @brief A quality tier to measure, with the most that any view may cost in it.
 */
struct BenchTier {
    Engine::GraphicsPreset preset    = Engine::GraphicsPreset::Max;
    float                  averageMs = 0.0f;
    float                  low1Ms    = 0.0f;  ///< For the average of the slowest 1% of the frames.
};

/**
 * @brief What the bench.json of a project says (docs/tools/testing.md, "Measuring a change").
 */
struct BenchPlan {
    float                  warmupSeconds = 10.0f;
    float                  seconds       = 20.0f;
    std::vector<BenchTier> tiers;
    std::vector<BenchView> views;
    std::filesystem::path  resultsDir;  ///< The folder logs/bench beside the file of the plan.
};

/**
 * @brief Read the file of a bench plan.
 *
 * @param file The path of the file.
 * @return The plan. Empty when the file is missing, is not JSON, or lacks something. The log says why.
 */
std::optional<BenchPlan> loadBenchPlan(const std::filesystem::path& file);

/// Close every menu in @p scene that pauses the game.
void closeMenus(Engine::Scene& scene);

/**
 * @brief Runs `vkm_runtime --bench`: it measures every view in every tier, reports which are within their budget, and ends the session.
 *
 * Add it after the behaviors, so that it wins over the game's camera and menus.
 */
class BenchSystem final : public Engine::System {
    public:
        /// What gives the time: the steady clock, or the clock of a test.
        using Now = std::chrono::steady_clock::time_point (*)();

        explicit BenchSystem(BenchPlan plan, Now now = &std::chrono::steady_clock::now);
        ~BenchSystem() override;

        BenchSystem(const BenchSystem& other) = delete;
        BenchSystem& operator=(const BenchSystem& other) = delete;

        BenchSystem(BenchSystem && other) = delete;
        BenchSystem& operator=(BenchSystem && other) = delete;

    public:
        void update(Engine::FrameContext& ctx) override;

        /// When the bench is closed before its last view, log that it wrote no report and that it failed.
        void shutdown(Engine::FrameContext& ctx) override;

        /// Whether the bench ran to its end, every view was steady and within its budget, every asset loaded, and the report was written.
        bool passed() const { return m_phase == Phase::Finished && m_passed; }

    private:
        /**
         * @brief What the bench is doing.
         */
        enum class Phase {
            Arriving,  ///< It waits until the world is there and shown.
            Settling,  ///< It waits until the world shows in the run's tier.
            Timing,    ///< The warm-up of the run, and then the frames that count.
            Between,   ///< A run ended in the last frame, and the next one begins in this frame.
            Finished
        };

        /**
         * @brief What a run has measured so far.
         *
         * Each run starts from an empty one.
         */
        struct Run {
            float                                  seconds = 0.0f;  ///< How long the run has lasted so far, with its warm-up.
            std::vector<float>                     frames;          ///< In milliseconds, without the warm-up.
            std::vector<float>                     busy;            ///< What the frame thread spent on each of frames before its present (FrameTimes::worked), in milliseconds.
            std::vector<float>                     gpu;             ///< The GPU's time for the newest frame it had answered by each of frames, where it answered one, in milliseconds.
            std::vector<float>                     latency;         ///< From reading a frame's input to showing its picture (FrameTimes::latency), for the newest frame known by each of frames, where one is, in milliseconds.
            std::vector<Engine::FrameWork::Report> work;            ///< The most that each job of the frame's work spent in one frame of frames, its GPU span as timed, in the order of FrameWork::report().
        };

    private:
        /**
         * @brief Set the tier, then begin the run or go on with it.
         *
         * If the view needs another scene, open that first.
         */
        void startView(Engine::FrameContext& ctx);

        /**
         * @brief Open the view's scene.
         *
         * The bench fails when it does not load.
         */
        void openScene(Engine::FrameContext& ctx);

        /**
         * @brief Whether @p world is the world of the view.
         *
         * For a view that names no scene, a world that the game has loaded since counts too.
         */
        bool isViewWorld(const Engine::Scene& world) const;

        /// Read the sun and the camera of a world that has just come, then start the view.
        void readWorld(Engine::FrameContext& ctx);

        /// Set the sun and the camera of the run, and cover the world until it is ready for them.
        void beginRun(Engine::FrameContext& ctx);

        /// Place the camera where the view has it now, and close the menus.
        void showView(Engine::FrameContext& ctx);

        /// Count one more frame of waiting for the world, and warn once when the wait is longer than a run.
        void waitOn(const Engine::FrameContext& ctx, float frameMs);

        /// Add what the last frame took to the run, a frame past its warm-up.
        void addFrame(const Engine::FrameContext& ctx, float frameMs);

        void endRun(Engine::FrameContext& ctx);
        void finish(Engine::FrameContext& ctx);

    private:
        BenchPlan m_plan;
        Now       m_now;

        size_t m_tier = 0;
        size_t m_view = 0;

        std::optional<std::chrono::steady_clock::time_point> m_last;             ///< When the last update read the clock. None before the first one.
        bool                                                 m_covered = false;  ///< Whether the world was covered in the frame that began then.
        float                                                m_waited  = 0.0f;   ///< Seconds since a run last showed a frame.
        Run                                                  m_run;

        Phase                       m_phase    = Phase::Arriving;
        bool                        m_passed   = true;
        uint64_t                    m_world    = 0;               ///< Scene::epoch of the view's world. 0 while its scene is being opened.
        float                       m_sceneSun = 0.0f;            ///< For a view without a sun of its own.
        Engine::EntityId            m_gameCamera;                 ///< For a view without a place of its own.
        Engine::Transform           m_gamePose;                   ///< Where m_gameCamera was when the world came.
        std::optional<std::string>  m_scene;                      ///< The scene that a view opened last. Empty while the world is the one the game started with.
        std::vector<nlohmann::json> m_results;                    ///< One record a run, for the report.
};

} // namespace Vkm::App

#pragma once

// Two ways to run the engine in a test: Game is a whole headless Engine, and World is only the session's services.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <vector>

#include "engine_app.h"
#include "engine.h"
#include "core/frame_context.h"
#include "core/services.h"
#include "resource/asset/mesh_asset.h"

#include "harness/scratch.h"

namespace Vkm::Test {

/**
 * @brief A headless engine with the standard systems, whose clock the test drives.
 *
 * Each frame runs exactly the ticks that were asked for and waits for the collider builds, so a run is the same on any machine. Engine::run can be called only once, so a Game runs once.
 */
class Game {
    public:
        explicit Game(uint32_t tickRate = 60);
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

        /// Hosts a game on @p port at @p tickRate, as vkm_server does.
        bool host(uint16_t port, uint32_t maxPlayers, uint32_t tickRate) {
            const Engine::InputMap& input = m_engine.input();
            m_engine.net().close();
            m_engine.net().setGame(tickRate, Engine::Project{}.maxLag, input.actionCount(), input.actionFingerprint());
            return m_engine.net().host(port, maxPlayers);
        }

        /// Joins the game at @p server at @p tickRate, as vkm_runtime does.
        bool join(const Network::Address& server, uint32_t tickRate) {
            const Engine::InputMap& input = m_engine.input();
            m_engine.net().close();
            m_engine.net().setGame(tickRate, Engine::Project{}.maxLag, input.actionCount(), input.actionFingerprint());
            return m_engine.net().connect(server);
        }

        Engine::Engine&  engine()  { return m_engine; }
        App::AppSystems& systems() { return m_systems; }

    private:
        Engine::Engine  m_engine;
        App::AppSystems m_systems;  ///< What setupEngineApp registered.
};

/**
 * @brief The session's services and a FrameContext over them, for a test of one system. Its window is never opened.
 */
struct World : Engine::Services {
    Engine::FrameContext ctx{*this};

    /// Runs @p system's fixedUpdate @p ticks times. Events are flushed before each tick and after the last.
    void tick(Engine::System& system, int ticks = 1);
};

/// A refresh so short that a frame's work has time for one piece only. Every other job then runs only the smallest pieces (FrameWork::PROGRESS_FRAMES).
constexpr float NO_TIME_REFRESH = std::numeric_limits<float>::min();

/**
 * @brief Start the builds that @p scene's colliders need and wait for them. A mesh that is still being decoded is not waited for.
 *
 * @param scene     The scene with the colliders.
 * @param resources The meshes and terrains the colliders are made of.
 */
void awaitColliders(Engine::Scene& scene, const Engine::ResourceManager& resources);

/**
 * @brief Create a project in the test's scratch folder and make it the open one, as a host does.
 *
 * @param name The project folder's name in UTF-8.
 * @return Its path. It holds an empty `scenes` and an empty `prefabs`.
 */
std::filesystem::path openProject(const std::string& name = "project");

/**
 * @brief Make @p root the open project without its gameplay module. No behavior is registered, so its files' behaviors are never taken for test behaviors of the same name.
 *
 * @param root The project's folder: an example, a template, or one of testProjects().
 */
void openTreeProject(const std::filesystem::path& root);

/// The projects in @p folder, sorted by path.
std::vector<std::filesystem::path> projectsIn(const std::filesystem::path& folder);

/// A project's files: the bytes by the path from the project's root, separated by `/`.
using ProjectFiles = std::map<std::string, std::string>;

/// Every file of the project at @p root but those in the folders that the tools make (Roots::PROJECT_FOLDERS).
ProjectFiles keptFiles(const std::filesystem::path& root);

/**
 * @brief Read one of the engine's shapes from the engine's cooked folder. The test fails here when it is not there.
 *
 * @param file One of EngineDefaults::Shapes.
 * @return The whole mesh, as cooked.
 */
Engine::MeshAsset engineShape(const std::string& file);

/// The engine's own tree, where the shaders are.
std::filesystem::path engineDir();

/// Whether this build is the engine tree's primary one, the only one that tools/vkm runs.
bool isPrimaryTree();

/// The folder of the projects that the tests read. A test names no example, because an example is free to change.
std::filesystem::path testProjects();

} // namespace Vkm::Test

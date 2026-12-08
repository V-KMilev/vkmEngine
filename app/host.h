#pragma once

#include <functional>
#include <optional>

#include "io/project/project.h"
#include "system/script/module/script_module.h"

#include "engine.h"
#include "engine_app.h"
#include "host_boot.h"

namespace Vkm::App {

/**
 * @brief One run of a program on its project: its Engine, the systems and the gameplay module, which belongs to runHost().
 */
class Host {
    public:
        /**
         * @brief Prepare a run of @p role on @p project.
         *
         * start() loads the gameplay into @p module.
         */
        Host(const HostRole& role, Engine::Project project, Engine::ScriptModule& module);
        ~Host();

        Host(const Host& other) = delete;
        Host& operator=(const Host& other) = delete;

        Host(Host && other) = delete;
        Host& operator=(Host && other) = delete;

    public:
        /**
         * @brief Make the Engine with its systems.
         *
         * In a host that plays the world of its project, this also opens the project's asset table, loads the gameplay module and gives the Engine the project.
         *
         * @return False when a host that plays has no project, or no module it can load. The log says why.
         */
        bool start();

        /**
         * @brief Load the world of the project, and run frames until it is there (bootPlayedWorld).
         *
         * Only for a host that plays it, after start().
         */
        bool playWorld();

        /// Run the frames of the Engine until its session ends (Engine::run).
        void run();

        /**
         * @brief The project that was read at the start.
         *
         * Without one, it has the default values and no name.
         */
        const Engine::Project& project() const { return m_project; }

        /// Call it after start().
        Engine::Engine& engine() { return *m_engine; }

        /// A host that plays loads it in start(), and the editor when its project opens.
        Engine::ScriptModule& module() { return m_module; }

        /// Call it after start().
        AppSystems& systems() { return *m_systems; }

        /**
         * @brief Whether run() was called.
         *
         * Until then the host is still starting.
         */
        bool hasRun() const { return m_ran; }

    private:
        const HostRole&               m_role;
        Engine::Project               m_project;
        Engine::ScriptModule&         m_module;
        std::optional<Engine::Engine> m_engine;       ///< Made by start().
        std::optional<AppSystems>     m_systems;      ///< Set by start().
        bool                          m_ran = false;
};

/**
 * @brief Run a program that uses an Engine: the first steps of runProgram(), then @p steps with a Host for the project.
 *
 * When @p steps fails before Host::run(), a windowed program tells its user that it cannot start (stoppedBeforeFrames). The gameplay module is unloaded last, after the Engine and the thread pool, because behaviors and a game's tasks run its code.
 *
 * @param argc  The argc of main.
 * @param argv  The argv of main. If argv[1] is not a flag, it names the project.
 * @param role  How this program differs from the others.
 * @param steps What the program does: read its flags, then start and run the Host.
 * @return What @p steps returns. It is EXIT_FAILURE, with the reason in the log, when the first steps failed or @p steps threw.
 */
int runHost(int argc, char** argv, const HostRole& role, const std::function<int(Host&)>& steps);

/**
 * @brief Load the gameplay module of the project.
 *
 * Call it before any scene is read.
 *
 * @param module Gets the loaded module. It must outlive the Engine whose behaviors it holds.
 * @param doing  "playing" or "serving", for the message when there is no module.
 * @return False when there is no module or it was refused (ScriptModule::load). The log says why.
 */
bool bootGameplayModule(Engine::ScriptModule& module, const char* doing);

/**
 * @brief Load the world of the session's project, its entry scene, and run frames until it is there.
 *
 * Call it after Engine::open().
 *
 * @param engine The engine that gets the world.
 * @param verb   "play" or "serve", for the message when there is no world.
 * @return False when the project has no entry scene, or the scene does not load. The log says which. True when the window was closed first.
 */
bool bootPlayedWorld(Engine::Engine& engine, const char* verb);

} // namespace Vkm::App

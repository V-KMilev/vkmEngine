#pragma once

#include <array>
#include <functional>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/frame_context.h"
#include "core/frame_job.h"
#include "core/member_job.h"
#include "core/system.h"

namespace Vkm::Platform {
class WindowSurface;
enum class WindowMode;
}

namespace Vkm::Engine {

/**
 * @brief The core of a running program: it owns the services and the systems of the session, and runs the main loop.
 */
class Engine {
    public:
        Engine();
        ~Engine();

        Engine(const Engine& other) = delete;
        Engine& operator=(const Engine& other) = delete;

        Engine(Engine && other) = delete;
        Engine& operator=(Engine && other) = delete;

    public:
        /**
         * @brief Run the main loop until the session ends, and then shut the systems down.
         *
         * It ends with quit(), when the system asks the process to stop, or with the window's close button where the host does not answer that itself (HostChrome::answersClose).
         *
         * An Engine runs one session only. A call after it has ended asserts. Without asserts it logs an error and runs no frame.
         */
        void run();

        /**
         * @brief Run frames as run() does until @p done returns true, but do not end the session.
         *
         * @param done Called before each frame.
         * @return False when the session ended before that. A later run() or the destructor then shuts the systems down.
         */
        bool runUntil(const std::function<bool()>& done);

        /**
         * @brief Create a system and add it to a stage, after the systems that are already there.
         *
         * Its init() is called before the first frame, or at once when the session already runs.
         *
         * @tparam T The type of the system.
         * @tparam Args The types of its constructor's arguments.
         * @param stage The stage of the frame it runs in.
         * @param args The arguments for its constructor.
         * @return The new system. The Engine owns it.
         */
        template<typename T, typename... Args>
        T& addSystem(SystemStage stage, Args&&... args) {
            auto system = std::make_unique<T>(std::forward<Args>(args)...);
            T& ref = *system;
            m_systemsByStage[static_cast<size_t>(stage)].push_back(std::move(system));
            if (m_session == Session::Running) ref.init(m_frame);
            return ref;
        }

        Scene&                scene()     { return m_frame.scene; }
        ResourceManager&      resources() { return m_frame.resources; }
        Clock&                clock()     { return m_frame.clock; }
        EventBus&             events()    { return m_frame.events; }
        Platform::InputState& device()    { return m_frame.device; }
        Platform::FramePacer& pacer()     { return m_frame.pacer; }

        /// Null before openWindow(), and always in a host that shows nothing.
        Platform::Window* window() { return m_frame.window.get(); }

        /**
         * @brief Open the window of the session on the primary monitor.
         *
         * Call it before the first frame.
         *
         * @param title   The text of its title bar.
         * @param mode    The mode it opens in.
         * @param surface The part of the host's render backend that connects it to the window.
         * @return The window. The session owns it.
         * @throws std::runtime_error when the constructor of Platform::Window throws.
         */
        Platform::Window& openWindow(
            const std::string& title,
            Platform::WindowMode mode,
            std::unique_ptr<Platform::WindowSurface> surface
        );

        /// End the session after this frame.
        void quit() { m_frame.ending = true; }

        /**
         * @brief The actions through which gameplay reads its input.
         */
        InputMap& input() { return m_frame.input; }

        /**
         * @brief What the editor tells the engine about the frame, such as the rectangle the scene is drawn in.
         *
         * Only the host writes it.
         */
        HostChrome& chrome() { return m_frame.chrome; }

        /**
         * @brief The render settings of this session: those of the project, with the changes the game made.
         */
        Graphics& graphics() { return m_frame.graphics; }

        /// What the player chose on a settings screen.
        PlayerStore& player() { return m_frame.player; }

        /**
         * @brief The network session.
         *
         * It is offline until the host calls NetSession::serve or NetSession::connect.
         */
        NetSession& net() { return m_frame.net; }

        /// What the game carries from world to world, for the module's spawn callbacks (ScriptModule::setupNetwork).
        TypeValues& carried() { return m_frame.carried; }

        /// The next world that was asked for.
        SceneChange& sceneChange() { return m_frame.sceneChange; }

        /// The frame's work that no frame waits for.
        FrameWork& work() { return m_frame.work; }

        /**
         * @brief Give the session @p project (openProject).
         *
         * Call it before the first tick, and before anybody joins.
         *
         * @param project What its project.json says.
         */
        void open(const Project& project);

        /// The game that this session plays, as open() got it.
        const Project& project() const { return m_frame.project; }

        /// The errors that the session recovered from, collected at the end of each frame.
        const EngineErrorLog& errors() const { return m_frame.errors; }

    private:
        using SystemList = std::vector<std::unique_ptr<System>>;

        /// The first frame starts the session, and it ends once.
        enum class Session : uint8_t { NotBegun, Running, Ended };

        /// The services, the debug drawing and the bodies drawn ahead, defined in engine.cpp so that a change to them rebuilds none of this header's includers.
        struct Parts;

    private:
        /**
         * @brief Call init() on every system, once, before the first frame.
         *
         * @return Whether frames may run. False when the session has already ended.
         */
        bool begin();

        /**
         * @brief Run one frame (docs/core/frame.md).
         *
         * @return False when the session has ended or the system asked the process to stop. Nothing ran then.
         */
        bool frame();

        /// Take in what arrived since the last frame: the events of the window, the packets of the session, the input of the devices, and the view that the ticks steer by.
        void readInputs();

        /// Run the ticks again that the server corrected, with the systems that take part in a replay (System::isReplayed).
        void replayTicks();

        /// Run the ticks that the clock has for this frame.
        void runTicks();

        /// Bring the colliders' triangles and ground up to date (buildColliderTriangles), and stop the clock while the world waits (docs/core/frame.md, "The fixed step").
        void readyTick();

        /// The next prefab that the server spawned and this client has to build, as a piece of the frame's work.
        std::optional<FrameJob::Piece> nextSpawn();

        /// Build it.
        uint64_t buildSpawn(uint64_t most);

        /// Run update() in every stage, with the moving bodies, and what an Animation moves, placed where they are by now (DrawnAhead).
        void runFrameStages();

        /**
         * @brief Call @p step on every system, stage by stage.
         *
         * The queued events are delivered before the Simulation stage.
         */
        void runStages(void (System::*step)(FrameContext&));

        /**
         * @brief Show the frame in the window, if there is one, and then wait as long as the frame pacer says.
         *
         * Behind a loading screen, a frame is not shown before its time for work has ended, and the pacer does not hold it. A frame of a minimized window lasts a refresh of the display at least.
         */
        void present();

        /**
         * @brief Close the network session and shut the systems down, once, after the last frame.
         *
         * The thread pool goes on, so a task that is still queued or running must own what it reads (docs/core/threading.md).
         */
        void end();

        void initSystems(FrameContext& ctx);
        void shutdownSystems(FrameContext& ctx);

    private:
        std::unique_ptr<Parts> m_parts;
        FrameContext           m_frame;  ///< Every system gets this one object, for the whole session, and the Engine reaches the services through it.

        MemberJob<Engine> m_spawns{*this, &Engine::nextSpawn, &Engine::buildSpawn};
        FrameLane         m_spawnLane;  ///< Its one job, m_spawns.

        Session m_session = Session::NotBegun;

        std::array<SystemList, static_cast<size_t>(SystemStage::Count)> m_systemsByStage;
};

} // namespace Vkm::Engine

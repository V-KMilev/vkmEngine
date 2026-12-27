#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "vkm_platform/process/local_connection.h"

#include "agent/agent_tools.h"
#include "log_tail.h"

namespace Vkm::Engine {

class BuildController;
struct EditorCoreContext;
struct EditorState;

/**
 * @brief Lets the AI agents of this computer's user into the open project, while Preferences::letAgentsIn is on.
 *
 * An agent's AgentCaller finds the door by a file in EditorSettings::agentDoors(). The file holds the project, the port and the word that a caller has to say, and only this user can read it.
 *
 * It runs on the frame's thread and never waits. While the preference is off, nothing listens.
 */
class AgentDoor {
    public:
        AgentDoor() = default;

        /// Sends the agents away, as an update() with the preference off.
        ~AgentDoor();

        AgentDoor(const AgentDoor& other) = delete;
        AgentDoor& operator=(const AgentDoor& other) = delete;

        AgentDoor(AgentDoor && other) = delete;
        AgentDoor& operator=(AgentDoor && other) = delete;

    public:
        /**
         * @brief Open or close as the preference and the open project say, let in who has called, and run the tools that the agents call.
         *
         * Call it once a frame. While a world is opening, the agents wait.
         *
         * @param ec    The frame.
         * @param build Builds the game's code for the agents too.
         */
        void update(EditorCoreContext& ec, BuildController& build);

        /// What the agents that have called a tool and are still here call themselves, the first to come first.
        std::vector<std::string> names() const;

    private:
        /// An agent with its line to us.
        struct Guest {
            std::unique_ptr<Platform::LocalConnection> connection;
            std::string                                name;  ///< Empty until its first call.
            std::unique_ptr<LogTail>                   log;   ///< The lines of this run that it has not read yet.
            AgentWork                                  work;  ///< What is left of the tool that it called last. Empty between two calls.
            std::chrono::steady_clock::time_point      end;   ///< AgentCall::end of that call.
            std::optional<std::string>                 scene; ///< Document::path as of its last answer, which gave it the numbers of that scene's entities. None before that.
        };

    private:
        /// Listen for agents of @p project, and write the file that tells an AgentCaller where.
        void open(const std::filesystem::path& project);

        /// Hang up on every agent, stop to listen and delete the file.
        void close();

        /// Open or close as the preference and the open project say.
        void follow(const EditorState& state);

        /// Let in who has called.
        void welcome();

        /// Go on with the tool of each agent, and forget those that have gone.
        void serveAll(EditorCoreContext& ec, BuildController& build);

        /// Go on with the tool that @p guest has called, or run the next one.
        void serve(EditorCoreContext& ec, BuildController& build, Guest& guest);

    private:
        std::filesystem::path                  m_project;   ///< The root of the project that it is open for, or was to be when it could not listen. Empty while it is closed.
        std::filesystem::path                  m_file;
        std::string                            m_greeting;  ///< What each caller is told first (DoorFile).
        std::optional<Platform::LocalListener> m_listener;
        std::vector<Guest>                     m_guests;
};

/**
 * @brief The agent's side of an AgentDoor, in the program that the agent starts (`vkm mcp`).
 */
class AgentCaller {
    public:
        /// Calls the editor that has the project at @p project open.
        explicit AgentCaller(std::filesystem::path project) : m_project(std::move(project)) {}
        ~AgentCaller() = default;

        AgentCaller(const AgentCaller& other) = delete;
        AgentCaller& operator=(const AgentCaller& other) = delete;

        AgentCaller(AgentCaller && other) = delete;
        AgentCaller& operator=(AgentCaller && other) = delete;

    public:
        /**
         * @brief Have the editor run a tool, and wait until it has.
         *
         * It connects by itself, and again after the editor was closed and opened.
         *
         * @param agent What the agent calls itself.
         * @param tool  One of agentTools().
         * @param given The tool's arguments, as the agent wrote them.
         * @return What the tool answered. A refusal, which says what the person has to do, when no editor lets agents into the project.
         */
        AgentAnswer call(const std::string& agent, const std::string& tool, const nlohmann::json& given);

    private:
        /// Whether an editor is there to talk to, after a try to connect when there was none.
        bool connect();

    private:
        std::filesystem::path                      m_project;
        std::unique_ptr<Platform::LocalConnection> m_editor;   ///< Null until the first call.
};

} // namespace Vkm::Engine

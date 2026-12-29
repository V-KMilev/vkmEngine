#pragma once

#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "chat/chat_session.h"

namespace Vkm::Platform {
class ChildProcess;
}

namespace Vkm::Engine {

class AcpSession;
class ClaudeCodeSession;
class Terminal;
struct AgentAnswer;
struct EditorCoreContext;
struct EditorState;

/// An agent that the chat offers by name.
struct KnownAgent {
    std::string name;
    std::string command;         ///< Starts it. Empty for the last of knownAgents().
    bool        hooks = false;   ///< Whether its program is Claude Code, which runs in the chat's terminal and tells by its hooks what happens (ClaudeCodeSession), whatever arguments it has. Any other speaks the Agent Client Protocol (AcpSession).
    std::string note;            ///< What it needs, such as a login.
    std::string page;            ///< The address of its maker's page on how to get what it needs.
    std::string pageSays;        ///< The words of the link to that page.
    std::string setup;           ///< A command of its maker that installs it or logs in. Empty for none.
    std::string setupOnWindows;  ///< The same in the file, where Windows needs another one. There knownAgents() has it as the setup.
    std::string setupSays;       ///< The words of the button that runs it, such as "Install Claude Code".

    std::vector<ChatChoice> choices;  ///< Of one with hooks: what the person may choose, by its commands `/model` and `/effort`. Any other offers its own.
};

/**
 * @brief The agents that the chat offers, as `assets/engine/editor/chat_agents.json` lists them.
 *
 * The last stands for any other, which the person starts by a command of their own. There are none when that file cannot be read.
 */
const std::vector<KnownAgent>& knownAgents();

/**
 * @brief The one of knownAgents() that @p command starts, or the last for a command that none of them has.
 *
 * There has to be one.
 */
const KnownAgent& knownAgent(const std::string& command);

/// What KnownAgent::setup does for the person on this computer.
enum class SetupUse : uint8_t {
    None,      ///< Nothing: there is no setup, or what it installs is there.
    Installs,  ///< It gets the program that starts the agent.
    LogsIn,    ///< It is that program itself, which logs the person in.
};

/// Look for the agent's program on this computer, which is no work for each frame.
SetupUse setupUse(const KnownAgent& agent);

/**
 * @brief The words of a command: a program, and what it is started with.
 *
 * @param command Words with spaces between them. One with a space inside stands in double quotes. No other sign has a meaning, as `~` or `$` has in a shell.
 */
std::vector<std::string> wordsOf(const std::string& command);

/**
 * @brief The chat with an AI agent that the editor starts as a program beside it, in the open project's folder.
 *
 * It ends with the project. The agent gets the editor's tools as one from outside does (AgentDoor).
 */
class Chat {
    public:
        Chat();

        /// Ends the agent's program and waits for it.
        ~Chat();

        Chat(const Chat& other) = delete;
        Chat& operator=(const Chat& other) = delete;

        Chat(Chat && other) = delete;
        Chat& operator=(Chat && other) = delete;

    public:
        /**
         * @brief Start an agent, in place of the one that is there, and let agents into the project.
         *
         * It begins with the next update().
         *
         * @param state   Its preferences take the command and, once there is a program to run, Preferences::letAgentsIn.
         * @param command As in KnownAgent.
         */
        void start(EditorState& state, const std::string& command);

        /**
         * @brief Run the setup of an agent in terminal(), and then start the agent.
         *
         * A setup that fails leaves its last words there, and nothing starts.
         *
         * @param state As for start().
         * @param agent One with a KnownAgent::setup.
         */
        void prepare(EditorState& state, const KnownAgent& agent);

        /// Forget why the last agent could not be started, once the person is about to start another.
        void forgetRefusal() { m_refusal.clear(); }

        /**
         * @brief Pass on what the agent and the person said, once a frame and after AgentDoor::update().
         *
         * @param ec   Its toasts say when the agent waits for the person or is done while the window is out of sight.
         * @param door AgentDoor::port(), by which the tools of the agent find this editor, and no other one that has the project open.
         */
        void update(EditorCoreContext& ec, uint16_t door);

        /**
         * @brief Take in what a hook of Claude Code was given.
         *
         * @param event As ClaudeCodeSession::shortened() leaves it.
         * @return What the hook has to write, which is nothing when no such talk runs.
         */
        AgentAnswer hear(const nlohmann::json& event);

        /// End the agent's program, and forget the conversation.
        void end();

        /// The conversation, or null when there is none.
        ChatSession* session();

        /**
         * @brief The terminal of Claude Code or of a setup, or null when neither runs.
         *
         * It stays once the program has ended by itself.
         */
        Terminal* terminal() { return m_terminal.get(); }

        /// How many programs have begun here, by which a window tells one from the next.
        int begun() const { return m_begun; }

        /// Whether an agent was started that has not begun yet, as a world is opening.
        bool waitsForWorld() const { return m_toOpen.has_value(); }

        /// Whether the agent waits for the person, in the conversation or in its terminal.
        bool waitsForPerson();

        /// Why no agent could be started, or empty when it could.
        const std::string& refusal() const { return m_refusal; }

        /// The last line that the agent's program wrote beside its messages, which can say why it does not answer yet.
        std::string lastError() const;

    private:
        /// A command whose program is on this computer.
        struct Command {
            std::filesystem::path    program;
            std::vector<std::string> args;
        };

    private:
        /// Find the program of @p command, or leave a refusal().
        std::optional<Command> found(const std::string& command);

        /// A program begins to work in the open project.
        void begin(const Command& command);

        /// Start the agent, whose tools call this editor at @p door.
        void open(uint16_t door);
        void openAgent(const Command& agent);
        void openClaudeCode(const Command& claude, const std::vector<ChatChoice>& offers);

        // One of these follows the program that runs.
        void followAgent();
        void followClaudeCode(const EditorCoreContext& ec);
        void followSetup(EditorState& state);

        /// Tell the person that the agent waits for them, or that it is done, when they do not see it.
        void tell(EditorState& state);

        /// Give the session each whole line that the agent wrote.
        void listen();

        /// End the program that runs, without waiting for it.
        void stopProgram();

    private:
        // An agent that speaks the protocol has the first two. Claude Code has the other two, and a setup a terminal alone.
        std::unique_ptr<Platform::ChildProcess> m_process;  ///< Null once it has ended.
        std::unique_ptr<AcpSession>             m_acp;
        std::unique_ptr<Terminal>               m_terminal;
        std::unique_ptr<ClaudeCodeSession>      m_claude;

        std::optional<Command> m_toOpen;     ///< The agent, until the door is open.
        uint16_t               m_door  = 0;  ///< Where its tools call. 0 before it has started.
        std::filesystem::path  m_project;    ///< The root of the project that it works in.
        int                    m_begun = 0;

        bool m_asks    = false;  ///< waitsForPerson() when tell() last looked.
        bool m_answers = false;  ///< Whether it was answering then.

        std::string m_line;           ///< What the agent is still writing.
        std::string m_errors;         ///< The end of what its program wrote beside its messages.
        int         m_plain = 0;      ///< The lines since its last message that were none.
        bool        m_deaf  = false;  ///< Whether its program takes no more input.
        std::string m_refusal;

        bool        m_drew = false;  ///< Whether the terminal of Claude Code showed something new since the session was last told.
        std::string m_next;          ///< The command to start() once the setup is done. Empty while no setup runs.

        std::vector<std::future<void>> m_ending;  ///< Of the threads that wait for programs to end.
};

} // namespace Vkm::Engine

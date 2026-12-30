#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "agent/agent_tools.h"
#include "chat/chat_session.h"

namespace Vkm::Engine {

/**
 * @brief The conversation with a Claude Code that runs in a terminal of the editor.
 *
 * Claude Code runs a hook at each event, a program that hands the event to hear() and gives the answer back. What the person says is typed into the terminal. There they can say and answer the same, and both places follow.
 */
class ClaudeCodeSession : public ChatSession {
    public:
        /// Types into the terminal, as a keyboard does.
        using Type = std::function<void(const std::string& keys)>;

        static constexpr const char* HOOK = "--hook";  ///< Has the editor's program be the hook, for the AgentDoor::port() that follows it.

    public:
        /**
         * @brief Follow a Claude Code that was just started with settings().
         *
         * @param type   Types into its terminal.
         * @param offers What the person may choose, each by the command of its ChatChoice::id. One is there once Claude Code says what counts.
         */
        ClaudeCodeSession(Type type, std::vector<ChatChoice> offers);
        ~ClaudeCodeSession() override;

        ClaudeCodeSession(const ClaudeCodeSession& other) = delete;
        ClaudeCodeSession& operator=(const ClaudeCodeSession& other) = delete;

        ClaudeCodeSession(ClaudeCodeSession && other) = delete;
        ClaudeCodeSession& operator=(ClaudeCodeSession && other) = delete;

    public:
        /**
         * @brief What Claude Code is started with (`--settings`), beside the person's own settings.
         *
         * They have it run the hook, also for its status line, which stays empty, and let it use the editor's tools that only read without a question.
         *
         * @param program The editor's, which runs as the HOOK. Its path from the root of the disk, on Windows of an .exe. Its folder has to be in the PATH of Claude Code too, as a shell runs the status line.
         * @param door    AgentDoor::port() of the editor that hears the events.
         */
        static nlohmann::json settings(const std::string& program, uint16_t door);

        /**
         * @brief Read an event, and leave its long texts out, such as a picture that a tool gave.
         *
         * The hook's program does it, so that no frame spends its time on them. A question stays whole, as the answer to it can carry what it came with.
         *
         * @param event What the hook was given, as JSON.
         */
        static nlohmann::json shortened(const std::string& event);

        /**
         * @brief Take in an event, or what the status line is given.
         *
         * @param event What the hook was given, shortened().
         * @return What the hook has to write. To a question that is the person's answer, which comes `later`.
         */
        AgentAnswer hear(const nlohmann::json& event);

        /**
         * @brief Type the words that wait, send them until Claude Code says that it has them, and notice when it waits for the person in its terminal.
         *
         * Call it once a frame, but not while no event can be heard.
         *
         * @param passed Since the last call.
         * @param drew   Whether the terminal shows something new since then.
         */
        void update(std::chrono::duration<float> passed, bool drew);

        void answer(const std::string& id) override;
        void cancel() override;
        void choose(const std::string& id, const std::string& value) override;
        void end(const std::string& why) override;

    private:
        /// A question whose hook waits for the answer.
        struct Asked {
            std::string                        event;    ///< As it came, as JSON.
            std::weak_ptr<std::string>         reply;    ///< What the hook writes, once it is not empty. Gone with the hook.
            std::map<std::string, std::string> answers;  ///< To what it wants to know, by ChatQuestion::words.
        };

        using Take = void (ClaudeCodeSession::*)(const nlohmann::json& event);

    private:
        /// What each event but a question does to the conversation, by its name.
        static const std::map<std::string, Take>& events();

        void prompt() override;
        void leave(const ChatQuestion& question) override;

        /// Take over what the status line is given: which choices count, and what is left.
        void readStatus(const nlohmann::json& status);

        /// Whether the text picks one of choices(), after which the status tells of it.
        bool isChoice(const std::string& text) const;

        /// Send what was typed until it has arrived, or leave it to the terminal once that has taken too long.
        void send(std::chrono::duration<float> before);

        /// Claude Code does not hear the chat, so the person goes on in its terminal with @p what stands there, and what it did not take still waits.
        void leaveToTerminal(Elsewhere what);

        void started(const nlohmann::json& event);
        void prompted(const nlohmann::json& event);
        void wrote(const nlohmann::json& event);
        void begun(const nlohmann::json& event);
        void ended(const nlohmann::json& event);
        void noticed(const nlohmann::json& event);
        void finished(const nlohmann::json& event);

        /// What was typed has arrived, and waits no longer.
        void arrived();

        /// Put a question to the person.
        AgentAnswer putQuestion(const nlohmann::json& event);

        /// Say no to question(), after which the agent, or the helper that asked, leaves what it does.
        void refuse();

        /// Answer the question about @p work for the person.
        void decide(const std::string& work, nlohmann::json decision);

        /**
         * @brief Take the question about @p work away, and have its hook write @p reply.
         *
         * @return Whether the hook still waits.
         */
        bool close(const std::string& work, const std::string& reply);

        /// Let each hook that waits go, with an answer that decides nothing.
        void letGo();

    private:
        Type                         m_type;
        std::vector<ChatChoice>      m_offers;
        std::string                  m_id;       ///< Claude Code's own for this conversation. Empty until it has begun.
        std::string                  m_stopped;  ///< Its own for the message whose answer was stopped last.
        std::map<std::string, Asked> m_asked;    ///< By ChatQuestion::work.

        bool                         m_drew = false;  ///< Whether its terminal has shown anything yet.
        std::chrono::duration<float> m_waited{0};     ///< Since the last event, key or question. While it starts, since its terminal showed something new.
};

} // namespace Vkm::Engine

#pragma once

#include <functional>
#include <map>
#include <string>

#include <nlohmann/json_fwd.hpp>

#include "agent/mcp_server.h"
#include "chat/chat_session.h"

namespace Vkm::Engine {

/// Where an agent works.
struct ChatPlace {
    std::string folder;  ///< The project's, from the root of the disk.
    ToolServer  tools;
};

/**
 * @brief A conversation in version 1 of the Agent Client Protocol.
 *
 * It is given each line that the agent's program writes, and gives each line that is to be written to it.
 */
class AcpSession : public ChatSession {
    public:
        /// Writes a line to the agent.
        using Send = std::function<void(const std::string& line)>;

    public:
        /// Greet the agent, and have it begin a conversation in @p place.
        AcpSession(ChatPlace place, Send send);
        ~AcpSession() override = default;

        AcpSession(const AcpSession& other) = delete;
        AcpSession& operator=(const AcpSession& other) = delete;

        AcpSession(AcpSession && other) = delete;
        AcpSession& operator=(AcpSession && other) = delete;

    public:
        /// Read a line that the agent wrote.
        void hear(const std::string& line);

        void answer(const std::string& id) override;
        void cancel() override;
        void login(const std::string& id) override;
        void choose(const std::string& id, const std::string& value) override;

    private:
        /// A request that has no answer yet.
        struct Request {
            std::string method;
            std::string value;  ///< Of a choice that is told of by no more than the answer: the one that counts from then on.
        };

    private:
        void prompt() override;
        void leave(const ChatQuestion& question) override;

        /// Send a request, and remember what it was until it is answered.
        void request(const std::string& method, nlohmann::json params, const std::string& value = {});

        /// Have the agent begin a conversation.
        void open();

        /// Have the agent answer the words @p text.
        void send(const std::string& text);

        // What a message of the agent is: the answer to a request of ours, a request of its own, or news.
        void answered(const nlohmann::json& message);
        void requested(const std::string& method, const nlohmann::json& id, const nlohmann::json& params);
        void informed(const nlohmann::json& update);

        // What the agent answered.
        void greeted(const nlohmann::json& result);
        void loggedIn();
        void opened(const nlohmann::json& result);
        void finished(const std::string& reason);
        void refused(const std::string& method, const nlohmann::json& error);

        /// Add @p text to the message @p id of the agent, or begin one.
        void write(const std::string& text, const std::string& id);

        /// Take over what the agent says of a piece of work.
        void follow(const nlohmann::json& update);

        /// Take over the agent's plan, which comes whole with each change, where it stands or below new words of the person.
        void readPlan(const nlohmann::json& update);

        void readChoices(const nlohmann::json& from);

        /// Read what an agent offers that has the protocol's older form of a choice alone.
        void readOlderChoices(const nlohmann::json& from);

        /// The value @p value of the choice @p id counts now.
        void count(const std::string& id, const std::string& value);

        void readUsage(const nlohmann::json& update);

        /// Read the limits of the account, which come whole with each change.
        void readLimits(const nlohmann::json& from);

    private:
        ChatPlace   m_place;
        Send        m_send;
        std::string m_id;                   ///< The agent's own for this conversation.
        bool        m_tellsLimits = false;  ///< Whether it can be asked for the limits of the account.

        int                    m_requests = 0;  ///< How many were sent.
        std::map<int, Request> m_unanswered;    ///< By its number.
};

} // namespace Vkm::Engine

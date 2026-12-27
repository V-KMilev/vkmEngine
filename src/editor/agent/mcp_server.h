#pragma once

#include <functional>
#include <optional>
#include <string>

#include <nlohmann/json_fwd.hpp>

#include "agent/agent_tools.h"

namespace Vkm::Engine {

/**
 * @brief Speaks the Model Context Protocol with one AI agent, a line of JSON at a time.
 *
 * It says which tools there are (agentTools), also while no editor is open, and passes each call on, but runs a tool that needs no editor itself. It answers the version without a handshake, and the older ones that begin with one.
 */
class McpServer {
    public:
        /// Runs a tool of the open editor for the agent that is called so (AgentCaller::call).
        using CallTool = std::function<AgentAnswer(const std::string& agent, const std::string& tool, const nlohmann::json& given)>;

    public:
        explicit McpServer(CallTool callTool) : m_callTool(std::move(callTool)) {}
        ~McpServer() = default;

        McpServer(const McpServer& other) = delete;
        McpServer& operator=(const McpServer& other) = delete;

        McpServer(McpServer && other) = delete;
        McpServer& operator=(McpServer && other) = delete;

    public:
        /**
         * @brief Do what a message of the agent asks.
         *
         * @param line The message.
         * @return The answer, on one line. None for a message that wants none.
         */
        std::optional<std::string> answer(const std::string& line);

    private:
        /// The result of @p method.
        nlohmann::json resultOf(const std::string& method, const nlohmann::json& params);

        /// The result of the tool that @p params names.
        nlohmann::json callTool(const nlohmann::json& params);

        /// Remember what the agent calls itself, where @p client says it.
        void meet(const nlohmann::json& client);

    private:
        CallTool    m_callTool;
        std::string m_agent = "An AI agent";  ///< What the agent calls itself, once it has said so.
};

} // namespace Vkm::Engine

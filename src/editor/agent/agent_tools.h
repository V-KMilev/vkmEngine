#pragma once

#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace Vkm::Engine {

class LogTail;
struct EditorCoreContext;

/// What a tool works with while it answers one call.
struct AgentCall {
    EditorCoreContext& ec;
    LogTail&           log;  ///< The lines of this run that the agent has not read yet.
};

/// What a tool answered.
struct AgentAnswer {
    std::string text;
    bool        refused = false;  ///< The tool did not do what was asked, and the text says why.
};

/// Why a tool did not do what an agent asked, in words that tell the agent what to do instead.
struct AgentRefusal : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// One thing that an agent can do in the editor.
struct AgentTool {
    const char* name;
    const char* what;  ///< Tells the agent what the tool does and when to use it.

    nlohmann::json (*schema)();  ///< Its arguments, as a JSON Schema.
    std::string (*answer)(AgentCall& call, const nlohmann::json& given);  ///< Throws an AgentRefusal when it cannot do what was asked.
};

inline constexpr size_t LONGEST_ANSWER = 32 * 1024;  ///< Of a tool, in bytes. About ten thousand tokens, and a longer one crowds out what the agent knew before it.

/**
 * @brief Every tool, in the order in which an agent reads them.
 *
 * docs/editor/agents.md says what makes a good one.
 */
const std::vector<AgentTool>& agentTools();

/// The one of agentTools() that is called @p name, or null.
const AgentTool* agentToolNamed(const std::string& name);

/**
 * @brief Run a tool for an agent.
 *
 * One that changes something answers a frame after its work, as an error of the engine becomes a message only then.
 *
 * @param call  What the tool works with.
 * @param name  One of agentTools().
 * @param given Its arguments, as the agent wrote them.
 * @return Its answer, cut at the end of a line when it is longer than LONGEST_ANSWER. An error of the editor is reported too.
 */
AgentAnswer runAgentTool(AgentCall& call, const std::string& name, const nlohmann::json& given);

} // namespace Vkm::Engine

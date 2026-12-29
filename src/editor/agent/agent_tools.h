#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace Vkm::Engine {

class BuildController;
class LogTail;
struct EditorCoreContext;

/// What a tool works with while it answers one call.
struct AgentCall {
    EditorCoreContext& ec;
    LogTail&           log;    ///< The lines of this run that the agent has not read yet.
    BuildController&   build;

    std::chrono::steady_clock::time_point end;  ///< When the agent has to have its answer, as many wait no longer. Work that needs more time says how it goes on.

    bool isOver() const { return std::chrono::steady_clock::now() >= end; }
};

struct AgentAnswer;

/// A tool's work, or what is left of it.
using AgentWork = std::function<AgentAnswer(AgentCall& call)>;

/// What a tool answered.
struct AgentAnswer {
    std::string text;
    bool        refused = false;    ///< The tool did not do what was asked, and the text says why.
    AgentWork   later   = nullptr;  ///< Set while the tool still works. Call it in each frame that follows until it gives an answer without one.
    std::string picture = {};       ///< A JPEG beside the text, as Base64, or empty.
};

/// Why a tool did not do what an agent asked, in words that tell the agent what to do instead.
struct AgentRefusal : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// One thing that an agent can do in the editor.
struct AgentTool {
    const char* name;
    std::string what;           ///< Tells the agent what the tool does and when to use it.
    bool        reads = false;  ///< Whether it changes nothing, so that an agent need not ask its person before.
    bool        files = false;  ///< Whether it works with the files under `assets/`, which the agent may have written just before (AgentDoor).

    nlohmann::json (*schema)() = nullptr;  ///< Its arguments, as a JSON Schema.
    AgentAnswer (*answer)(AgentCall& call, const nlohmann::json& given) = nullptr;  ///< Throws an AgentRefusal when it cannot do what was asked. Null where `alone` is set.
    AgentAnswer (*alone)(const nlohmann::json& given) = nullptr;                    ///< In place of `answer`, for a tool that needs no editor.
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
 * @return Its answer, with what the editor told the person meanwhile. It is cut at the end of a line when it is longer than LONGEST_ANSWER. An error of the editor is reported too.
 */
AgentAnswer runAgentTool(AgentCall& call, const std::string& name, const nlohmann::json& given);

/// Run a tool that needs no editor (AgentTool::alone), as runAgentTool() does.
AgentAnswer runAlone(const AgentTool& tool, const nlohmann::json& given);

/**
 * @brief Throw an AgentRefusal when @p given does not read as a value of @p shape does, with words on what belongs there.
 *
 * @param given What an agent wrote. A key that it leaves out is fine.
 * @param shape A ReflectJson::shapeOf(). Null takes anything.
 * @param where The path of the value, for the words, as ReflectJson::childPath() makes it. Empty for a tool's own arguments.
 */
void refuseUnfit(const nlohmann::json& given, const nlohmann::json& shape, const std::string& where);

/// Throw an AgentRefusal while the person drags something, or has not finished the change of a value.
void letPersonFinish(const EditorCoreContext& ec);

} // namespace Vkm::Engine

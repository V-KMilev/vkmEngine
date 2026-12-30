#include "chat/chat_work.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/agent_tools.h"
#include "agent/json_rpc.h"
#include "agent/mcp_server.h"
#include "chat/chat_session.h"
#include "chat/chat_text.h"

namespace Vkm::Engine {

namespace {

using nlohmann::json;
using namespace JsonRpc;

// A list has a line for each of its values, and a text stands as it is.
std::string argumentsIn(const json& input) {
    const auto written = [](const json& value) { return value.is_string() ? value.get<std::string>() : lineOf(value); };
    std::string out;
    for (const auto& [name, value] : input.items()) {
        addLine(out, name + ":" + (value.is_array() ? "" : " " + written(value)));
        if (!value.is_array()) continue;
        for (const json& one : value) addLine(out, "  " + written(one));
    }
    return out;
}

std::string firstLineOf(const std::string& text) { return text.substr(0, text.find('\n')); }

// Takes a text out of what a tool is given, as it is shown elsewhere.
std::string extract(json& input, const char* name) {
    std::string text = textIn(input, name);
    if (!text.empty()) input.erase(name);
    return text;
}

} // namespace

std::string editorTool(const std::string& name) {
    const std::string server = McpServer::NAME;
    for (const AgentTool& tool : agentTools()) {
        for (const std::string& before : {server + ": ", "mcp__" + server + "__", server + "_"}) {
            if (name == before + tool.name) return tool.name;
        }
    }
    return {};
}

void nameWork(ChatEntry& entry, const std::string& title) {
    const std::string tool = editorTool(title);
    if (title.empty() || (!tool.empty() && tool == entry.tool)) return;
    entry.tool = tool;
    entry.text = tool.empty() ? firstLineOf(title) : tool;
}

void giveWork(ChatEntry& entry, json input) {
    if (std::string why = extract(input, "description"); !why.empty()) entry.why = std::move(why);
    if (!entry.tool.empty()) {
        if (const std::string what = extract(input, "title"); !what.empty()) entry.text = entry.tool + ": " + firstLineOf(what);
    }
    if (std::string given = argumentsIn(input); !given.empty()) entry.given = std::move(given);
}

std::string changedLines(const std::string& path, const std::string& was, const std::string& is) {
    const std::vector<std::string_view> before = linesOf(was);
    const std::vector<std::string_view> after  = linesOf(is);
    const size_t least = std::min(before.size(), after.size());
    size_t head = 0;
    while (head < least && before[head] == after[head]) ++head;
    size_t tail = 0;
    while (tail < least - head && before[before.size() - 1 - tail] == after[after.size() - 1 - tail]) ++tail;

    std::string out = path;
    const auto add = [&](const std::vector<std::string_view>& lines, const char* sign) {
        for (size_t i = head; i < lines.size() - tail; ++i) out.append("\n").append(sign).append(lines[i]);
    };
    add(before, "- ");
    add(after, "+ ");
    return out;
}

void addLine(std::string& text, const std::string& line) {
    if (!text.empty()) text += '\n';
    text += line;
}

} // namespace Vkm::Engine

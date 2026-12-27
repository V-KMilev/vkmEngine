#pragma once

#include <string>

#include <nlohmann/json_fwd.hpp>

namespace Vkm::Engine {

struct ChatEntry;

/// The tool of the editor's (AgentTool::name) that an agent's @p name for its work means, which each agent writes in a way of its own, or empty for any other work.
std::string editorTool(const std::string& name);

/**
 * @brief Name the work @p entry as an agent does.
 *
 * A tool of the editor's keeps the words on what it does when its name comes again, as some agents send it without them.
 *
 * @param title The agent's name for it.
 */
void nameWork(ChatEntry& entry, const std::string& title);

/// Write down what the work @p entry is done with, and what it is for where @p input says it.
void giveWork(ChatEntry& entry, nlohmann::json input);

/// The file @p path, and below it the lines that a change from @p was to @p is takes out and puts in, as ChatEntry::changes has them.
std::string changedLines(const std::string& path, const std::string& was, const std::string& is);

/// Put @p line below @p text.
void addLine(std::string& text, const std::string& line);

} // namespace Vkm::Engine

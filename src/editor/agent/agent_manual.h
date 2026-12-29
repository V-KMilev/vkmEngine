#pragma once

#include <string>

namespace Vkm::Engine {

/**
 * @brief The engine's manual (docs/), as an agent reads it.
 */
namespace AgentManual {

/**
 * @brief A page of the manual, or one section of it.
 *
 * @param page    Its path in docs/, such as "render" or "reference/components".
 * @param section The words of a heading, in any case. Empty for the whole page.
 * @return The text, in Markdown.
 * @throw AgentRefusal when there is no such page or section, naming those that there are.
 */
std::string read(const std::string& page, const std::string& section);

/**
 * @brief The sections that hold every word of @p words, in any case.
 *
 * Those with the most of them in their heading come first.
 *
 * @param words Words, with spaces between them.
 * @return A line for each section, with its page, its heading and the line that holds the most of the words.
 */
std::string search(const std::string& words);

} // namespace AgentManual

} // namespace Vkm::Engine

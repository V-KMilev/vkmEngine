#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Vkm::Engine {

/// Some words of one style.
struct ChatSpan {
    enum class Style : uint8_t { Plain, Strong, Code, Link };

    Style       style = Style::Plain;
    std::string text;  ///< With a line break where the agent made one.
    std::string href;  ///< Of a link: its address, which begins with http:// or https://.
};

/// A part of a message that begins on a line of its own.
struct ChatBlock {
    enum class Kind : uint8_t {
        Paragraph,
        Heading,
        Item,   ///< Of a list.
        Quote,
        Code,   ///< Shown as it is written, letter under letter.
        Table,
    };

    /// The words of one cell of a table.
    using Cell = std::vector<ChatSpan>;

    Kind                  kind  = Kind::Paragraph;
    int                   depth = 0;  ///< Of an item: how many lists it is inside.
    std::string           mark;       ///< Of an item: its number, such as "2.". Empty for a dot.
    std::vector<ChatSpan> spans;      ///< Of all but code and a table.
    std::string           code;       ///< Of code: its lines.

    std::vector<std::vector<Cell>> rows;  ///< Of a table. The first is its heading, and each has as many cells as that one.
};

/**
 * @brief Give the lines of @p text, which has to outlive them.
 *
 * A line break at its end begins no further line.
 */
std::vector<std::string_view> linesOf(std::string_view text);

/**
 * @brief Read what an agent wrote in Markdown.
 *
 * It knows what agents use in an answer: paragraphs, headings, lists, quotes, code, tables, bold words, and links to the web, also a bare address. Of a slanted word and of a link to a file it shows the words. Anything else is shown as it is written.
 *
 * @param written The message, which may still grow.
 */
std::vector<ChatBlock> chatBlocks(std::string_view written);

} // namespace Vkm::Engine

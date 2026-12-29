#include "chat/chat_text.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <utility>

namespace Vkm::Engine {

namespace {

using Kind  = ChatBlock::Kind;
using Style = ChatSpan::Style;

constexpr std::string_view FENCE          = "```";
constexpr size_t           INDENT         = 2;               ///< The least spaces that put a list into another.
constexpr int              DEEPEST        = 4;
constexpr size_t           MOST_COLUMNS   = 64;              ///< Of a table. What stands past them belongs to the last. ImGui draws fewer than 512.
constexpr std::string_view SIGNS          = "`*[<h";         ///< What a style, a link or an address may begin with.
constexpr std::string_view NOT_IN_ADDRESS = " \t\r\"<>`";
constexpr std::string_view ENDS_SENTENCE  = ".,:;!?'*_~]}";  ///< Signs that belong to the text after an address, and not to it.

bool begins(std::string_view text, std::string_view with) { return text.substr(0, with.size()) == with; }

std::string_view trimmed(std::string_view text) {
    const size_t first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

// The number of an item with the sign after it, such as "2." or "2)". Empty for what is no such item.
std::string_view numberOf(std::string_view line) {
    const size_t digits = std::min(line.find_first_not_of("0123456789"), line.size());
    const bool numbered = digits > 0 && digits + 1 < line.size() && (line[digits] == '.' || line[digits] == ')') && line[digits + 1] == ' ';
    return numbered ? line.substr(0, digits + 1) : std::string_view{};
}

bool isDotted(std::string_view line) {
    return line.size() > 1 && (line[0] == '-' || line[0] == '*' || line[0] == '+') && line[1] == ' ';
}

bool isRule(std::string_view line) {
    return line.size() >= 3 && line.find_first_not_of(line[0]) == std::string_view::npos && (line[0] == '-' || line[0] == '*' || line[0] == '_');
}

// The line of dashes below the heading of a table, which may stand in a quote.
bool isUnderline(std::string_view line) {
    const bool drawn = line.find_first_not_of("|-: \t\r>") == std::string_view::npos;
    return drawn && line.find('|') != std::string_view::npos && line.find('-') != std::string_view::npos;
}

void add(std::vector<ChatSpan>& spans, Style style, std::string_view text, std::string_view address = {}) {
    if (text.empty()) return;
    const bool goesOn = !spans.empty() && spans.back().style == style && spans.back().href == address;
    if (goesOn) spans.back().text += text;
    else        spans.push_back({style, std::string(text), std::string(address)});
}

// Whether a text begins with an address of the web.
bool isWeb(std::string_view text) {
    for (const std::string_view scheme : {"https://", "http://"}) {
        if (begins(text, scheme)) return text.size() > scheme.size();
    }
    return false;
}

// Whether an address says what opens it. A file has a point or a slash before the number of its line, and a disk of Windows has one letter.
bool hasScheme(std::string_view address) {
    const size_t colon = address.find(':');
    return colon != std::string_view::npos && colon > 1 && address.substr(0, colon).find_first_of("./\\") == std::string_view::npos;
}

// The address of the web that a text begins with, without what ends the sentence or a bracket round it. Empty when there is none.
std::string_view addressIn(std::string_view text) {
    if (!isWeb(text)) return {};
    std::string_view address = text.substr(0, text.find_first_of(NOT_IN_ADDRESS));
    auto unopened = std::count(address.begin(), address.end(), ')') - std::count(address.begin(), address.end(), '(');
    while (ENDS_SENTENCE.find(address.back()) != std::string_view::npos || (address.back() == ')' && unopened > 0)) {
        if (address.back() == ')') --unopened;
        address.remove_suffix(1);
    }
    return isWeb(address) ? address : std::string_view{};
}

// What stands at the head of a text with signs round it. Without words it is none.
struct Marked {
    std::string_view words;
    std::string_view address;  ///< Of a link to the web.
    std::string_view after;    ///< The text that follows it.
};

// Where the bracket closes that was opened right before a text. Others may stand in between. The search ends where the next link begins.
size_t closingIn(std::string_view text) {
    int open = 1;
    for (size_t i = 0; i < text.size() && text[i] != '['; ++i) {
        if (text[i] == '(') ++open;
        if (text[i] == ')' && --open == 0) return i;
    }
    return std::string_view::npos;
}

// A file of the project is known by its words. An address that may open a program is no link, so it stays in sight.
Marked linkIn(std::string_view text) {
    const size_t end = text.find_first_of("[]", 1);
    if (end == std::string_view::npos || !begins(text.substr(end), "](")) return {};
    const std::string_view rest = text.substr(end + 2);
    const size_t closing = closingIn(rest);
    if (closing == std::string_view::npos) return {};
    const std::string_view address = rest.substr(0, closing);
    const bool web = isWeb(address) && address.find_first_of(NOT_IN_ADDRESS) == std::string_view::npos;
    if (!web && hasScheme(address)) return {};
    return {text.substr(1, end - 1), web ? address : std::string_view{}, rest.substr(closing + 1)};
}

// An address between "<" and ">".
Marked angledIn(std::string_view text) {
    const std::string_view address = addressIn(text.substr(1));
    const std::string_view after   = text.substr(1 + address.size());
    if (!begins(after, ">")) return {};
    return {address, address, after.substr(1)};
}

// Between two single stars. A star that multiplies has no words.
Marked slantedIn(std::string_view text) {
    const size_t end = text.find('*', 1);
    if (end == std::string_view::npos || end < 2) return {};
    const std::string_view words = text.substr(1, end - 1);
    const std::string_view after = text.substr(end + 1);
    const bool inWord = !after.empty() && std::isalnum(static_cast<unsigned char>(after.front()));
    if (words.front() == ' ' || words.back() == ' ' || inWord) return {};
    return {words, {}, after};
}

Marked markedIn(std::string_view text) {
    switch (text.front()) {
        case '[': return linkIn(text);
        case '<': return angledIn(text);
        case '*': return slantedIn(text);
        default:  return {};
    }
}

// The styles of a paragraph's words. A sign that opens nothing is a sign of the text.
std::vector<ChatSpan> spansOf(std::string_view text, Style plain = Style::Plain) {
    std::vector<ChatSpan> spans;
    while (!text.empty()) {
        const size_t sign = text.find_first_of(SIGNS);
        add(spans, plain, text.substr(0, sign));
        if (sign == std::string_view::npos) break;
        text.remove_prefix(sign);

        const size_t closed = text.front() == '`' ? text.find('`', 1) : std::string_view::npos;
        if (closed != std::string_view::npos) {
            add(spans, Style::Code, text.substr(1, closed - 1));
            text.remove_prefix(closed + 1);
            continue;
        }
        if (begins(text, "**") && (plain == Style::Strong || text.find("**", 2) != std::string_view::npos)) {
            plain = plain == Style::Strong ? Style::Plain : Style::Strong;
            text.remove_prefix(2);
            continue;
        }
        if (const Marked marked = markedIn(text); !marked.words.empty()) {
            for (const ChatSpan& span : spansOf(marked.words, plain)) {
                if (marked.address.empty()) add(spans, span.style, span.text, span.href);
                else                        add(spans, Style::Link, span.text, marked.address);
            }
            text = marked.after;
            continue;
        }
        if (const std::string_view address = addressIn(text); !address.empty()) {
            add(spans, Style::Link, address, address);
            text.remove_prefix(address.size());
            continue;
        }
        add(spans, plain, text.substr(0, 1));
        text.remove_prefix(1);
    }
    return spans;
}

// What stands between the signs "|" of a table's line. Such a sign in code or after a "\" is one of the text.
std::vector<std::string> cellsOf(std::string_view line) {
    std::vector<std::string> cells(1);
    bool coded = false;
    for (size_t i = begins(line, "|") ? 1 : 0; i < line.size(); ++i) {
        if (line[i] == '`') coded = !coded && line.find('`', i + 1) != std::string_view::npos;
        if (line[i] == '|' && !coded) {
            cells.emplace_back();
            continue;
        }
        if (begins(line.substr(i), "\\|")) ++i;
        cells.back() += line[i];
    }
    // The sign at the end of the line begins no further cell.
    if (cells.size() > 1 && cells.back().empty()) cells.pop_back();
    return cells;
}

// Reads a message line by line.
class Reader {
    public:
        Reader() = default;
        ~Reader() = default;

        Reader(const Reader& other) = delete;
        Reader& operator=(const Reader& other) = delete;

        Reader(Reader && other) = delete;
        Reader& operator=(Reader && other) = delete;

    public:
        // The next line says whether this one is the heading of a table.
        void read(std::string_view line, std::string_view next) {
            const bool quoted = begins(trimmed(line), ">");
            if (!m_fenced && quoted != m_quoted) {
                close();
                m_quoted = quoted;
            }
            if (quoted && m_quoted) {
                line.remove_prefix(line.find('>') + 1);
                if (begins(line, " ")) line.remove_prefix(1);
            }
            const std::string_view words = trimmed(line);
            const bool celled = words.find('|') != std::string_view::npos;
            if (begins(words, FENCE)) {
                close();
                m_fenced = !m_fenced;
                if (m_fenced) m_blocks.emplace_back().kind = Kind::Code;
            } else if (m_fenced) {
                m_blocks.back().code.append(line) += '\n';
            } else if (words.empty() || isRule(words)) {
                close();
            } else if (celled && (m_tableLines > 0 || isUnderline(next))) {
                readRow(words);
            } else {
                readWords(words, line.find_first_not_of(" \t"));
            }
        }

        std::vector<ChatBlock> done() {
            close();
            for (ChatBlock& block : m_blocks) {
                if (block.kind == Kind::Code && !block.code.empty()) block.code.pop_back();
            }
            return std::move(m_blocks);
        }

    private:
        void readRow(std::string_view line) {
            if (m_tableLines == 0) {
                close();
                m_blocks.emplace_back().kind = Kind::Table;
            }
            // The second is the one of dashes.
            if (++m_tableLines == 2) return;

            std::vector<std::vector<ChatBlock::Cell>>& rows = m_blocks.back().rows;
            std::vector<std::string> cells = cellsOf(line);
            const size_t columns = rows.empty() ? std::min(cells.size(), MOST_COLUMNS) : rows.front().size();
            for (size_t i = columns; i < cells.size(); ++i) cells[columns - 1] += "|" + cells[i];
            cells.resize(columns);
            std::vector<ChatBlock::Cell>& row = rows.emplace_back();
            for (const std::string& cell : cells) row.push_back(spansOf(trimmed(cell)));
        }

        void readWords(std::string_view words, size_t indent) {
            const size_t signs = words.find_first_not_of('#');
            if (signs != 0 && signs != std::string_view::npos && words[signs] == ' ') {
                begin(Kind::Heading, 0, {}, trimmed(words.substr(signs)));
                close();
                return;
            }
            const int depth = std::min(static_cast<int>(indent / INDENT), DEEPEST);
            if (isDotted(words)) {
                begin(Kind::Item, depth, {}, trimmed(words.substr(1)));
            } else if (const std::string_view number = numberOf(words); !number.empty()) {
                begin(Kind::Item, depth, number, trimmed(words.substr(number.size())));
            } else if (m_text.empty()) {
                begin(m_quoted ? Kind::Quote : Kind::Paragraph, 0, {}, words);
            } else {
                m_text.append("\n").append(words);
            }
        }

        void begin(Kind kind, int depth, std::string_view mark, std::string_view text) {
            close();
            m_blocks.push_back({kind, depth, std::string(mark), {}, {}, {}});
            m_text = text;
        }

        // The words that were read belong to the last block.
        void close() {
            m_tableLines = 0;
            if (m_text.empty()) return;
            m_blocks.back().spans = spansOf(m_text);
            m_text.clear();
        }

    private:
        std::vector<ChatBlock> m_blocks;
        std::string            m_text;                ///< The words of the last block, which may go on in the next line.
        bool                   m_fenced     = false;  ///< Whether a block of code is open.
        bool                   m_quoted     = false;  ///< Whether the lines are those of a quote.
        size_t                 m_tableLines = 0;      ///< How many lines of a table were read. 0 while none is open.
};

} // namespace

std::vector<std::string_view> linesOf(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        lines.push_back(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    return lines;
}

std::vector<ChatBlock> chatBlocks(std::string_view written) {
    const std::vector<std::string_view> lines = linesOf(written);
    Reader reader;
    for (size_t i = 0; i < lines.size(); ++i) reader.read(lines[i], i + 1 < lines.size() ? lines[i + 1] : std::string_view{});
    return reader.done();
}

} // namespace Vkm::Engine

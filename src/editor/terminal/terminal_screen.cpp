#include "terminal/terminal_screen.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "base/utf8.h"

namespace Vkm::Engine {

namespace {

using Cells = std::vector<TerminalCell>;

constexpr char     ESCAPE      = '\x1b';
constexpr char32_t JOINER      = 0x200D;   ///< Between two signs that are drawn as one.
constexpr int      TAB_WIDTH   = 8;
constexpr int      MAX_NUMBER  = 0xFFFF;   ///< In a command. A larger one means as much.
constexpr size_t   MAX_CONTROL = 4096;     ///< The length of a command with numbers, in bytes. What goes on longer is none.
constexpr size_t   MAX_MESSAGE = 1 << 18;  ///< The same for a message. The longest ones are texts that a program copies, and a frame has the time to read one of 190 KB.

// Whether a screen that gets higher takes lines back from above. On Windows the system has a screen of its own, which gets empty rows below instead, and it draws that one over this one.
#ifdef _WIN32
constexpr bool TAKES_BACK = false;
#else
constexpr bool TAKES_BACK = true;
#endif

// What the letters from ` to ~ stand for while a program draws frames with them.
constexpr char32_t FRAME_PARTS[] = U"\u25C6\u2592\u2409\u240C\u240D\u240A\u00B0\u00B1\u2424\u240B\u2518\u2510\u250C\u2514\u253C\u23BA\u23BB\u2500\u23BC\u23BD\u251C\u2524\u2534\u252C\u2502\u2264\u2265\u03C0\u2260\u00A3\u00B7";

struct Range {
    char32_t first;
    char32_t last;
};

// The letters that take two places: W and F in EastAsianWidth.txt of Unicode 17, without the marks.
constexpr Range WIDE_LETTERS[] = {
    {0x1100, 0x115F}, {0x231A, 0x231B}, {0x2329, 0x232A}, {0x23E9, 0x23EC}, {0x23F0, 0x23F0}, {0x23F3, 0x23F3}, {0x25FD, 0x25FE}, {0x2614, 0x2615},
    {0x2630, 0x2637}, {0x2648, 0x2653}, {0x267F, 0x267F}, {0x268A, 0x268F}, {0x2693, 0x2693}, {0x26A1, 0x26A1}, {0x26AA, 0x26AB}, {0x26BD, 0x26BE},
    {0x26C4, 0x26C5}, {0x26CE, 0x26CE}, {0x26D4, 0x26D4}, {0x26EA, 0x26EA}, {0x26F2, 0x26F3}, {0x26F5, 0x26F5}, {0x26FA, 0x26FA}, {0x26FD, 0x26FD},
    {0x2705, 0x2705}, {0x270A, 0x270B}, {0x2728, 0x2728}, {0x274C, 0x274C}, {0x274E, 0x274E}, {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2795, 0x2797},
    {0x27B0, 0x27B0}, {0x27BF, 0x27BF}, {0x2B1B, 0x2B1C}, {0x2B50, 0x2B50}, {0x2B55, 0x2B55}, {0x2E80, 0x3029}, {0x302E, 0x303E}, {0x3041, 0x3096},
    {0x309B, 0x3247}, {0x3250, 0xA4C6}, {0xA960, 0xA97C}, {0xAC00, 0xD7A3}, {0xF900, 0xFAFF}, {0xFE10, 0xFE19}, {0xFE30, 0xFE6B}, {0xFF01, 0xFF60},
    {0xFFE0, 0xFFE6}, {0x16FE0, 0x16FE3}, {0x16FF0, 0x18DF2}, {0x1AFF0, 0x1B2FB}, {0x1D300, 0x1D376}, {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E},
    {0x1F191, 0x1F19A}, {0x1F200, 0x1F320}, {0x1F32D, 0x1F335}, {0x1F337, 0x1F37C}, {0x1F37E, 0x1F393}, {0x1F3A0, 0x1F3CA}, {0x1F3CF, 0x1F3D3}, {0x1F3E0, 0x1F3F0},
    {0x1F3F4, 0x1F3F4}, {0x1F3F8, 0x1F3FA}, {0x1F400, 0x1F43E}, {0x1F440, 0x1F440}, {0x1F442, 0x1F4FC}, {0x1F4FF, 0x1F53D}, {0x1F54B, 0x1F54E}, {0x1F550, 0x1F567},
    {0x1F57A, 0x1F57A}, {0x1F595, 0x1F596}, {0x1F5A4, 0x1F5A4}, {0x1F5FB, 0x1F64F}, {0x1F680, 0x1F6C5}, {0x1F6CC, 0x1F6CC}, {0x1F6D0, 0x1F6D2}, {0x1F6D5, 0x1F6DF},
    {0x1F6EB, 0x1F6EC}, {0x1F6F4, 0x1F6FC}, {0x1F7E0, 0x1F7F0}, {0x1F90C, 0x1F93A}, {0x1F93C, 0x1F945}, {0x1F947, 0x1F9FF}, {0x1FA70, 0x1FAF8}, {0x20000, 0x3FFFD},
};

// What takes no place of its own: the marks on the letters that the editor's fonts have, the signs that join others or choose how one looks, and the skin colors.
constexpr Range MARKS[] = {
    {0x7F, 0x9F}, {0x300, 0x36F}, {0x483, 0x489}, {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF}, {0x200B, 0x200F}, {0x2028, 0x202E}, {0x2060, 0x206F},
    {0x20D0, 0x20FF}, {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0xFEFF, 0xFEFF}, {0x1F3FB, 0x1F3FF}, {0xE0000, 0xE0FFF},
};

template<size_t N>
bool isIn(const Range (&ranges)[N], char32_t letter) {
    const Range* after = std::upper_bound(std::begin(ranges), std::end(ranges), letter, [](char32_t value, const Range& range) { return value < range.first; });
    return after != std::begin(ranges) && letter <= std::prev(after)->last;
}

int widthOf(char32_t letter) {
    if (letter < 0x7F) return 1;
    if (isIn(MARKS, letter)) return 0;
    return isIn(WIDE_LETTERS, letter) ? 2 : 1;
}

// Whether these are the first bytes of a letter whose rest has yet to come.
bool isCut(std::string_view bytes) {
    const unsigned char lead = static_cast<unsigned char>(bytes[0]);
    const size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    return bytes.size() < length && std::all_of(bytes.begin() + 1, bytes.end(), [](char byte) { return (byte & 0xC0) == 0x80; });
}

// The numbers of a command, at least one. One that is left out is 0.
std::vector<int> numbersIn(std::string_view given) {
    std::vector<int> numbers(1);
    for (const char letter : given) {
        if (letter == ';') numbers.push_back(0);
        else               numbers.back() = std::min(numbers.back() * 10 + (letter - '0'), MAX_NUMBER);
    }
    return numbers;
}

uint16_t mixedColor(int red, int green, int blue) {
    const auto fiveBits = [](int part) { return std::min(part, 0xFF) >> 3; };
    return static_cast<uint16_t>(TerminalCell::MIXED | fiveBits(red) << 10 | fiveBits(green) << 5 | fiveBits(blue));
}

// One of the 256 colors that have a number: the sixteen with a name, a cube of six steps a side, and 24 grays.
uint16_t numberedColor(int number) {
    if (number < 16) return static_cast<uint16_t>(number + 1);
    if (number >= 232) {
        const int gray = 8 + (number - 232) * 10;
        return mixedColor(gray, gray, gray);
    }
    const auto level = [](int step) { return step == 0 ? 0 : 55 + step * 40; };
    const int place = number - 16;
    return mixedColor(level(place / 36), level(place / 6 % 6), level(place % 6));
}

// The color that stands after the number at @p at, as "5;number" or "2;red;green;blue". It moves @p at to the last number of it.
uint16_t colorAfter(const std::vector<int>& numbers, size_t& at) {
    const auto next = [&] { return at + 1 < numbers.size() ? numbers[++at] : 0; };
    const int kind = next();
    if (kind == 5) return numberedColor(next() & 0xFF);
    if (kind != 2) return 0;
    const int red   = next();
    const int green = next();
    const int blue  = next();
    return mixedColor(red, green, blue);
}

// Before the places from @p column on change: a wide letter whose second half stands there goes whole.
void cutWide(Cells& cells, int column) {
    const size_t half = static_cast<size_t>(column);
    if (half >= cells.size() || !(cells[half].look & TerminalCell::HALF)) return;
    cells[half - 1] = {0, 0, 0, cells[half - 1].ground};
    cells[half]     = {0, 0, 0, cells[half].ground};
}

// Make a line as long as the screen is wide.
void fillOut(Cells& cells, int columns, TerminalCell blank = {}) {
    cutWide(cells, columns);
    cells.resize(static_cast<size_t>(columns), blank);
}

// Take off the empty places at the end.
void trim(Cells& cells) {
    while (!cells.empty() && cells.back().letter == 0 && cells.back().look == 0 && cells.back().ground == 0) cells.pop_back();
}

} // namespace

TerminalScreen::TerminalScreen(int columns, int rows) {
    resize(columns, rows);
}

void TerminalScreen::feed(std::string_view bytes) {
    // Taken out while it is read, as a command can put a new screen in place of this one.
    std::string unread = std::exchange(m_unread, {});
    unread += bytes;

    size_t at = 0;
    while (at < unread.size()) {
        const std::string_view rest = std::string_view(unread).substr(at);
        size_t length = 0;
        if (rest[0] == ESCAPE) {
            length = readCommand(rest);
        } else if (static_cast<unsigned char>(rest[0]) < ' ') {
            obeyLetter(rest[0]);
            length = 1;
        } else if (!isCut(rest)) {
            write(Utf8::next(rest, length));
        }
        if (length == 0) break;
        at += length;
    }
    unread.erase(0, at);
    m_unread = std::move(unread);
}

size_t TerminalScreen::readCommand(std::string_view bytes) {
    if (bytes.size() < 2) return 0;
    switch (bytes[1]) {
        case '[': return readControl(bytes);
        case ']': case 'P': case 'X': case '^': case '_': return readMessage(bytes);
        default: break;
    }
    if (bytes[1] < ' ') return 1;
    if (bytes[1] >= '0') {
        obeyEscape(bytes[1]);
        return 2;
    }
    if (bytes.size() < 3) return 0;
    if (bytes[1] == '(') m_page.cursor.drawsLines = bytes[2] == '0';
    return 3;
}

size_t TerminalScreen::readControl(std::string_view bytes) {
    const size_t most = std::min(bytes.size(), MAX_CONTROL);
    size_t end = 2;
    while (end < most && bytes[end] >= ' ' && bytes[end] <= '?') ++end;
    if (end == most) return most < MAX_CONTROL ? 0 : most;
    // Where something else stands, this is no command, and what stands there is read for itself.
    if (bytes[end] < '@' || bytes[end] > '~') return end;
    obeyControl(bytes.substr(2, end - 2), bytes[end]);
    return end + 1;
}

size_t TerminalScreen::readMessage(std::string_view bytes) {
    bytes = bytes.substr(0, MAX_MESSAGE);
    const size_t end = std::min(bytes.find_first_of("\a\x1b", std::max<size_t>(std::exchange(m_searched, 0), 2)), bytes.size());
    if (end == bytes.size() || (bytes[end] == ESCAPE && end + 1 == bytes.size())) {
        if (bytes.size() == MAX_MESSAGE) return MAX_MESSAGE;
        m_searched = end;
        return 0;
    }
    // A bell or ESC \ ends it. Any other ESC begins a new command, and this was no message.
    const bool isWhole = bytes[end] == '\a' || bytes[end + 1] == '\\';
    if (isWhole && bytes[1] == ']') m_messages.emplace_back(bytes.substr(2, end - 2));
    return isWhole && bytes[end] == ESCAPE ? end + 2 : isWhole ? end + 1 : end;
}

void TerminalScreen::obeyLetter(char letter) {
    Cursor& cursor = m_page.cursor;
    switch (letter) {
        case '\b': moveTo(cursor.row, std::min(cursor.column, m_columns - 1) - 1); break;
        case '\t': cursor.column = std::max(cursor.column, std::min((cursor.column / TAB_WIDTH + 1) * TAB_WIDTH, m_columns - 1)); break;
        case '\n': case '\v': case '\f': feedLine(); break;
        case '\r': cursor.column = 0; break;
        default: break;
    }
}

void TerminalScreen::obeyEscape(char what) {
    Cursor& cursor = m_page.cursor;
    switch (what) {
        case '7': m_page.saved = cursor; break;
        case '8':
            cursor = m_page.saved;
            moveTo(cursor.row, cursor.column);
            break;
        case 'D': feedLine(); break;
        case 'E':
            cursor.column = 0;
            feedLine();
            break;
        case 'M':
            if (cursor.row == m_top) scrollDown(m_top, 1);
            else                     moveTo(cursor.row - 1, cursor.column);
            break;
        case 'c': *this = TerminalScreen(m_columns, m_rows); break;
        default: break;
    }
}

void TerminalScreen::obeyControl(std::string_view given, char what) {
    const bool isMode = !given.empty() && given[0] == '?' && (what == 'h' || what == 'l');
    if (isMode) given.remove_prefix(1);
    // Any other sign beside the numbers makes it another command than the one that ends alike.
    if (given.find_first_not_of("0123456789;") != std::string_view::npos) return;

    const std::vector<int> numbers = numbersIn(given);
    if (isMode) {
        for (const int mode : numbers) setMode(mode, what == 'h');
        return;
    }

    const int row    = m_page.cursor.row;
    const int column = std::min(m_page.cursor.column, m_columns - 1);
    const int kind   = numbers[0];
    const int count  = std::max(numbers[0], 1);
    const int second = numbers.size() > 1 ? numbers[1] : 0;
    switch (what) {
        case 'A': moveTo(row - count, column); break;
        case 'B': moveTo(row + count, column); break;
        case 'C': moveTo(row, column + count); break;
        case 'D': moveTo(row, column - count); break;
        case 'E': moveTo(row + count, 0); break;
        case 'F': moveTo(row - count, 0); break;
        case 'G': moveTo(row, count - 1); break;
        case 'd': moveTo(count - 1, column); break;
        case 'H': case 'f': moveTo(count - 1, second - 1); break;
        case 'Z': moveTo(row, ((column + TAB_WIDTH - 1) / TAB_WIDTH - count) * TAB_WIDTH); break;
        case 'J':
            if (kind == 3) {
                m_page.dropped += m_page.lines.size() - static_cast<size_t>(m_rows);
                m_page.lines.erase(m_page.lines.begin(), at(0));
                break;
            }
            for (int other = kind == 0 ? row + 1 : 0; other < (kind == 1 ? row : m_rows); ++other) erase(other, 0, m_columns);
            [[fallthrough]];
        case 'K': erase(row, kind == 0 ? column : 0, kind == 1 ? column + 1 : m_columns); break;
        case 'X': erase(row, column, std::min(column + count, m_columns)); break;
        case '@': insertLetters(count); break;
        case 'P': removeLetters(count); break;
        case 'L': if (row >= m_top && row <= m_bottom) scrollDown(row, count); break;
        case 'M': if (row >= m_top && row <= m_bottom) scrollUp(row, count); break;
        case 'S': scrollUp(m_top, count); break;
        case 'T': scrollDown(m_top, count); break;
        case 'b': for (int i = std::min(count, m_columns - m_page.cursor.column); i > 0; --i) write(m_lastLetter); break;
        case 'm': setPen(numbers); break;
        case 'c': m_answers += "\x1b[?62;22;52c"; break;
        case 'n':
            if (kind == 5) m_answers += "\x1b[0n";
            if (kind == 6) m_answers += "\x1b[" + std::to_string(row + 1) + ';' + std::to_string(column + 1) + 'R';
            break;
        case 'r': setScrollRows(count - 1, (second == 0 ? m_rows : std::min(second, m_rows)) - 1); break;
        case 's': obeyEscape('7'); break;
        case 'u': obeyEscape('8'); break;
        default: break;
    }
}

void TerminalScreen::setMode(int mode, bool on) {
    switch (mode) {
        case 1:    m_applicationKeys = on; break;
        case 7:    m_wraps           = on; break;
        case 25:   m_showsCursor     = on; break;
        case 2004: m_marksPaste      = on; break;
        case 1049:
            if (on == m_fullScreen) break;
            m_fullScreen = on;
            std::swap(m_page, m_covered);
            if (on) {
                m_page = {};
                m_page.lines.resize(static_cast<size_t>(m_rows));
                m_page.cursor = m_covered.cursor;
            }
            moveTo(m_page.cursor.row, m_page.cursor.column);
            break;
        default: break;
    }
}

void TerminalScreen::setPen(const std::vector<int>& numbers) {
    struct Look {
        int      on;
        int      off;
        uint32_t bit;
    };
    constexpr Look LOOKS[] = {
        {1, 22, TerminalCell::BOLD}, {2, 22, TerminalCell::DIM}, {3, 23, TerminalCell::ITALIC},
        {4, 24, TerminalCell::UNDERLINED}, {7, 27, TerminalCell::REVERSED}, {9, 29, TerminalCell::STRUCK},
    };

    TerminalCell& pen = m_page.cursor.pen;
    for (size_t i = 0; i < numbers.size(); ++i) {
        const int number = numbers[i];
        for (const Look& look : LOOKS) {
            if (number == look.on)  pen.look |= look.bit;
            if (number == look.off) pen.look &= ~look.bit;
        }
        if (number == 0)                         pen        = {};
        else if (number >= 30 && number <= 37)   pen.ink    = numberedColor(number - 30);
        else if (number >= 90 && number <= 97)   pen.ink    = numberedColor(number - 90 + 8);
        else if (number >= 40 && number <= 47)   pen.ground = numberedColor(number - 40);
        else if (number >= 100 && number <= 107) pen.ground = numberedColor(number - 100 + 8);
        else if (number == 38)                   pen.ink    = colorAfter(numbers, i);
        else if (number == 48)                   pen.ground = colorAfter(numbers, i);
        else if (number == 58)                   colorAfter(numbers, i);
        else if (number == 39)                   pen.ink    = 0;
        else if (number == 49)                   pen.ground = 0;
    }
}

void TerminalScreen::write(char32_t letter) {
    Cursor& cursor = m_page.cursor;
    if (cursor.drawsLines && letter >= '`' && letter <= '~') letter = FRAME_PARTS[letter - '`'];

    const int width     = widthOf(letter);
    const bool isJoined = std::exchange(m_lastLetter, letter) == JOINER;
    if (width == 0 || isJoined) return;

    if (cursor.column + width > m_columns) {
        if (m_wraps) {
            at(cursor.row)->goesOn = true;
            cursor.column = 0;
            feedLine();
        } else {
            cursor.column = m_columns - width;
        }
    }

    Cells& cells     = at(cursor.row)->cells;
    const auto first = static_cast<size_t>(cursor.column);
    cursor.column += width;
    if (cells.capacity() == 0) cells.reserve(static_cast<size_t>(m_columns));
    if (cells.size() < first + static_cast<size_t>(width)) cells.resize(first + static_cast<size_t>(width));
    cutWide(cells, static_cast<int>(first));
    cutWide(cells, cursor.column);
    cells[first]        = cursor.pen;
    cells[first].letter = letter;
    if (width == 2) cells[first + 1] = {0, cursor.pen.look | TerminalCell::HALF, cursor.pen.ink, cursor.pen.ground};
}

void TerminalScreen::moveTo(int row, int column) {
    m_page.cursor.row    = std::clamp(row, 0, m_rows - 1);
    m_page.cursor.column = std::clamp(column, 0, m_columns - 1);
}

void TerminalScreen::feedLine() {
    const bool isLast = m_page.cursor.row == m_bottom;
    if (isLast) scrollUp(m_top, 1);
    moveTo(m_page.cursor.row + (isLast ? 0 : 1), m_page.cursor.column);
}

void TerminalScreen::erase(int row, int from, int to) {
    Line& line   = *at(row);
    Cells& cells = line.cells;
    cutWide(cells, from);
    cutWide(cells, to);
    if (to == m_columns) {
        line.goesOn = false;
        cells.resize(std::min(cells.size(), static_cast<size_t>(from)));
    }
    if (to < m_columns || blank().ground != 0) {
        cells.resize(std::max(cells.size(), static_cast<size_t>(to)));
        std::fill(cells.begin() + from, cells.begin() + to, blank());
    }
    trim(cells);
}

void TerminalScreen::insertLetters(int count) {
    Cells& cells     = at(m_page.cursor.row)->cells;
    const int column = std::min(m_page.cursor.column, m_columns - 1);
    fillOut(cells, m_columns);
    cutWide(cells, column);
    cells.insert(cells.begin() + column, static_cast<size_t>(std::min(count, m_columns - column)), blank());
    fillOut(cells, m_columns);
    trim(cells);
}

void TerminalScreen::removeLetters(int count) {
    Cells& cells     = at(m_page.cursor.row)->cells;
    const int column = std::min(m_page.cursor.column, m_columns - 1);
    const int end    = std::min(column + count, m_columns);
    fillOut(cells, m_columns);
    cutWide(cells, column);
    cutWide(cells, end);
    cells.erase(cells.begin() + column, cells.begin() + end);
    fillOut(cells, m_columns, blank());
    trim(cells);
}

void TerminalScreen::scrollUp(int top, int count) {
    count = std::min(count, m_bottom - top + 1);
    if (m_fullScreen || top > 0) {
        std::rotate(at(top), at(top + count), at(m_bottom + 1));
        std::fill_n(at(m_bottom + 1 - count), count, blankLine());
        return;
    }
    // Those that leave the screen's own top stay above it.
    std::deque<Line>& lines = m_page.lines;
    lines.insert(at(m_bottom + 1), static_cast<size_t>(count), blankLine());
    for (int row = -count; row < 0; ++row) at(row)->cells.shrink_to_fit();
    for (; lines.size() > MAX_ABOVE + static_cast<size_t>(m_rows); ++m_page.dropped) lines.pop_front();
}

void TerminalScreen::scrollDown(int top, int count) {
    count = std::min(count, m_bottom - top + 1);
    std::rotate(at(top), at(m_bottom + 1 - count), at(m_bottom + 1));
    std::fill_n(at(top), count, blankLine());
}

void TerminalScreen::setScrollRows(int first, int last) {
    if (first >= last) return;
    m_top    = first;
    m_bottom = last;
    moveTo(0, 0);
}

void TerminalScreen::resize(int columns, int rows) {
    // A wide letter needs two columns.
    columns = std::max(columns, 2);
    rows    = std::max(rows, 1);
    fit(m_page, rows, m_fullScreen);
    if (m_fullScreen) fit(m_covered, rows, false);
    m_columns = columns;
    m_rows    = rows;
    m_top     = 0;
    m_bottom  = rows - 1;
    moveTo(m_page.cursor.row, m_page.cursor.column);
}

void TerminalScreen::fit(Page& page, int rows, bool fullScreen) const {
    std::deque<Line>& lines = page.lines;
    const size_t above = lines.size() - static_cast<size_t>(m_rows);
    const auto below        = [&] { return static_cast<int>(lines.size() - above); };
    // Empty rows below the cursor go before a line does.
    while (below() > rows && below() > page.cursor.row + 1 && lines.back().cells.empty()) lines.pop_back();
    while ((TAKES_BACK ? static_cast<int>(lines.size()) : below()) < rows) lines.emplace_back();

    const int moved = below() - rows;
    page.cursor.row = std::max(page.cursor.row - moved, 0);
    page.saved.row  = std::max(page.saved.row - moved, 0);
    if (fullScreen) lines.erase(lines.begin(), lines.end() - rows);
}

std::string TerminalScreen::drainAnswers() {
    return std::exchange(m_answers, {});
}

std::vector<std::string> TerminalScreen::drainMessages() {
    return std::exchange(m_messages, {});
}

std::string TerminalScreen::pressed(TerminalKey key, TerminalMods mods) const {
    // The number and the letter that a key is written with. The first four are written another way.
    struct Code {
        int  number;
        char letter;
    };
    constexpr Code CODES[] = {
        {0, 0}, {0, 0}, {0, 0}, {0, 0}, {1, 'A'}, {1, 'B'}, {1, 'C'}, {1, 'D'}, {1, 'H'}, {1, 'F'}, {2, '~'}, {3, '~'}, {5, '~'}, {6, '~'},
        {1, 'P'}, {1, 'Q'}, {1, 'R'}, {1, 'S'}, {15, '~'}, {17, '~'}, {18, '~'}, {19, '~'}, {20, '~'}, {21, '~'}, {23, '~'}, {24, '~'},
    };
    static_assert(std::size(CODES) == static_cast<size_t>(TerminalKey::Count));

    switch (key) {
        // A line feed begins a new line in an agent's prompt, and is an Enter to a shell.
        case TerminalKey::Enter:     return mods.shift || mods.alt ? "\n" : "\r";
        case TerminalKey::Tab:       return mods.shift ? "\x1b[Z" : "\t";
        case TerminalKey::Backspace: return mods.ctrl || mods.alt ? "\x1b\x7f" : "\x7f";
        case TerminalKey::Escape:    return "\x1b";
        default: break;
    }
    const Code code = CODES[static_cast<size_t>(key)];
    const std::string number = std::to_string(code.number);
    const int held = (mods.shift ? 1 : 0) + (mods.alt ? 2 : 0) + (mods.ctrl ? 4 : 0);
    if (held != 0)          return "\x1b[" + number + ';' + std::to_string(held + 1) + code.letter;
    if (code.letter == '~') return "\x1b[" + number + '~';
    return (m_applicationKeys || key >= TerminalKey::F1 ? "\x1bO" : "\x1b[") + std::string(1, code.letter);
}

std::string TerminalScreen::pressed(char32_t letter, TerminalMods mods) {
    std::string bytes = mods.alt ? "\x1b" : "";
    Utf8::append(bytes, mods.ctrl ? letter & 0x1F : letter);
    return bytes;
}

std::string TerminalScreen::pasted(std::string_view text) const {
    std::string bytes;
    for (const char letter : text) {
        const bool isControl = static_cast<unsigned char>(letter) < ' ' || letter == 0x7F;
        // Without its marks, a paste would press Enter and Tab with these two.
        if (!isControl)                          bytes += letter;
        else if (m_marksPaste && letter == '\n') bytes += '\r';
        else if (m_marksPaste && letter == '\t') bytes += letter;
    }
    return m_marksPaste ? "\x1b[200~" + bytes + "\x1b[201~" : bytes;
}

TerminalPlace TerminalScreen::cursor() const {
    return {endLine() - static_cast<size_t>(m_rows - m_page.cursor.row), std::min(m_page.cursor.column, m_columns - 1)};
}

std::string TerminalScreen::text(TerminalPlace from, TerminalPlace to) const {
    std::string text;
    for (size_t number = std::max(from.line, firstLine()); number <= to.line && number < endLine(); ++number) {
        const Line& line  = m_page.lines[number - m_page.dropped];
        const size_t size = line.cells.size();
        const size_t end  = number == to.line ? std::min(static_cast<size_t>(to.column), size) : size;
        std::string part;
        for (size_t i = number == from.line ? static_cast<size_t>(from.column) : 0; i < end; ++i) {
            if (line.cells[i].look & TerminalCell::HALF) continue;
            Utf8::append(part, line.cells[i].letter == 0 ? U' ' : line.cells[i].letter);
        }
        if (!line.goesOn) part.erase(part.find_last_not_of(' ') + 1);
        text += part;
        if (number != to.line && !line.goesOn) text += '\n';
    }
    return text;
}

} // namespace Vkm::Engine

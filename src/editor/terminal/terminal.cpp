#include "terminal/terminal.h"

#include <array>
#include <chrono>
#include <cstdio>

#include "base/utf8.h"

namespace Vkm::Engine {

namespace {

constexpr std::chrono::milliseconds FRAME_SHARE{2};  ///< How long one frame reads what a program writes. The rest waits for the next.

constexpr size_t PIECE      = 64;    ///< How much is read between two looks at the clock, in bytes. A command of four can color the whole screen.
constexpr size_t MAX_UNSENT = 4096;  ///< In bytes. A program that asks and does not read gets no more answers.

constexpr int FIRST_COLUMNS = 100;  ///< Until it is drawn, and as large as its window.
constexpr int FIRST_ROWS    = 30;

// They describe the terminal that the editor was started from. A program that finds them speaks to that one.
constexpr const char* OTHER_TERMINAL[] = {"TERM_PROGRAM", "TERM_PROGRAM_VERSION", "TMUX", "TMUX_PANE", "STY", "COLUMNS", "LINES"};

constexpr std::string_view TO_CLIPBOARD = "52;c;";

std::vector<std::pair<std::string, std::string>> environmentOf(const TerminalProgram& program) {
    std::vector<std::pair<std::string, std::string>> variables = program.environment;
    variables.emplace_back("TERM", "xterm-256color");
    variables.emplace_back("COLORTERM", "truecolor");
    // The screen shows a link's words alone, so its address has to stand among them.
    variables.emplace_back("FORCE_HYPERLINK", "0");
    for (const char* name : OTHER_TERMINAL) variables.emplace_back(name, "");
    return variables;
}

constexpr uint8_t NO_DIGIT = 64;

// What each sign of Base64 stands for, and NO_DIGIT for any other byte. A search for each sign would take longer than a frame has.
constexpr std::array<uint8_t, 256> DIGITS = [] {
    std::array<uint8_t, 256> digits{};
    for (uint8_t& digit : digits) digit = NO_DIGIT;
    uint8_t next = 0;
    for (const char sign : std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/")) digits[static_cast<unsigned char>(sign)] = next++;
    return digits;
}();

std::string fromBase64(std::string_view coded) {
    std::string bytes;
    uint32_t held = 0;
    int bits = 0;
    for (const char sign : coded) {
        const uint8_t digit = DIGITS[static_cast<unsigned char>(sign)];
        if (digit == NO_DIGIT) break;
        held = held << 6 | digit;
        bits += 6;
        if (bits < 8) continue;
        bits  -= 8;
        bytes += static_cast<char>(held >> bits & 0xFF);
    }
    return bytes;
}

} // namespace

Terminal::Terminal(const TerminalProgram& program)
    : m_screen(FIRST_COLUMNS, FIRST_ROWS)
{
    // Where it does not start, its output says why.
    if (!m_process.start(program.program, program.args, program.folder, {FIRST_COLUMNS, FIRST_ROWS}, environmentOf(program))) update();
}

bool Terminal::update() {
    const auto begun = std::chrono::steady_clock::now();
    bool wrote = false;
    m_copied.clear();
    do {
        if (m_unread.empty()) m_unread = m_process.takeOutput();
        if (m_unread.empty()) break;
        m_screen.feed(std::string_view(m_unread).substr(0, PIECE));
        m_unread.erase(0, PIECE);
        wrote = true;

        std::string answers = m_screen.drainAnswers();
        for (const std::string& message : m_screen.drainMessages()) answers += obey(message);
        if (m_process.unsent() < MAX_UNSENT) m_process.write(answers);
    } while (std::chrono::steady_clock::now() - begun < FRAME_SHARE);
    return wrote;
}

void Terminal::resize(int columns, int rows) {
    if (columns == m_screen.columns() && rows == m_screen.rows()) return;
    m_screen.resize(columns, rows);
    m_process.resize({m_screen.columns(), m_screen.rows()});
}

std::string Terminal::obey(const std::string& message) {
    if (message == "11;?") {
        const auto part = [](int shift) { return (GROUND >> shift & 0xFF) * 0x101; };
        char ground[32];
        snprintf(ground, sizeof(ground), "\x1b]11;rgb:%04x/%04x/%04x\x1b\\", part(16), part(8), part(0));
        return ground;
    }
    if (message.compare(0, TO_CLIPBOARD.size(), TO_CLIPBOARD) == 0) m_copied = Utf8::mended(fromBase64(std::string_view(message).substr(TO_CLIPBOARD.size())));
    return {};
}

} // namespace Vkm::Engine

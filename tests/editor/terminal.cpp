// The editor's terminal: what it makes of a program's bytes, and what the person's keys and mouse do in it.

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "panels/terminal_view.h"
#include "terminal/terminal.h"
#include "terminal/terminal_screen.h"

#include "editor/desk.h"
#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// All that a terminal holds, from the oldest line on, without the empty rows at its end.
std::string allOf(const TerminalScreen& screen) {
    std::string text = screen.text({screen.firstLine(), 0}, {screen.endLine() - 1, screen.columns()});
    text.erase(text.find_last_not_of('\n') + 1);
    return text;
}

// The rows of a screen, with a bar between two.
std::string rowsOf(const TerminalScreen& screen) {
    std::string rows;
    for (size_t line = screen.endLine() - static_cast<size_t>(screen.rows()); line < screen.endLine(); ++line) {
        rows += screen.text({line, 0}, {line, screen.columns()});
        if (line + 1 < screen.endLine()) rows += '|';
    }
    return rows;
}

bool alike(const TerminalScreen& a, const TerminalScreen& b) {
    const auto same = [](const TerminalCell& x, const TerminalCell& y) { return x.letter == y.letter && x.look == y.look && x.ink == y.ink && x.ground == y.ground; };
    if (a.firstLine() != b.firstLine() || a.endLine() != b.endLine() || !(a.cursor() == b.cursor())) return false;
    for (size_t line = a.firstLine(); line < a.endLine(); ++line) {
        if (!std::equal(a.line(line).begin(), a.line(line).end(), b.line(line).begin(), b.line(line).end(), same)) return false;
    }
    return true;
}

} // namespace

TEST("what a program writes to a terminal stands in its place") {
    const struct {
        std::string bytes;
        std::string rows;
    } cases[] = {
        {"one\r\ntwo", "one|two||"},
        {"0123456789ab", "0123456789|ab||"},
        {"\x1b[?7l0123456789ab", "012345678b|||"},
        {"abc\rX\x1b[2CY", "XbcY|||"},
        {"a\tb\b\bc", "a      cb|||"},
        {"\x1b[3;4Hx\x1b[Ay", "|    y|   x|"},
        {"ab\x1b" "7\x1b[3;3Hx\x1b" "8c", "abc||  x|"},
        {"a\x1b[3b", "aaaa|||"},
        // A wide letter takes two places and goes whole, and a sign that joins or marks others takes none.
        {"\u65E5\u672C\x1b[2Gx", " x\u672C|||"},
        {"012345678\u65E5", "012345678|\u65E5||"},
        {"\U0001F468\u200D\U0001F469!", "\U0001F468!|||"},
        {"e\u0301x", "ex|||"},
        {"\x1b(0lqk\x1b(Blq", "\u250C\u2500\u2510lq|||"},
        // What is erased, put in and taken out.
        {"abcdef\x1b[3D\x1b[K", "abc|||"},
        {"abcdef\x1b[3D\x1b[1K", "    ef|||"},
        {"abcdef\r\x1b[2X", "  cdef|||"},
        {"abcdef\x1b[3G\x1b[2@", "ab  cdef|||"},
        {"abcdef\x1b[3G\x1b[2P", "abef|||"},
        {"1\r\n2\r\n3\x1b[2H\x1b[L", "1||2|3"},
        {"1\r\n2\r\n3\x1b[2H\x1b[M", "1|3||"},
        {"1\r\n2\r\n3\x1b[2H\x1b[J", "1|||"},
        {"1\r\n2\r\n3\x1b[2H\x1b[1J", "||3|"},
        // Rows two and three scroll, and the others stay.
        {"1\r\n2\r\n3\r\n4\x1b[2;3r\x1b[3H\n", "1|3||4"},
        {"1\r\n2\x1b[H\x1bM", "|1|2|"},
        // What it does not know, and what is no command, takes nothing else with it.
        {"\x1b]0;a title\x07x", "x|||"},
        {"\x1bP1;2|data\x1b\\x", "x|||"},
        {"\x1b[>4;1mx\x1b[3\ny", "x| y||"},
        {"\xFFx\xE6\x97y", "\uFFFDx\uFFFD\uFFFDy|||"},
        // A program with the whole screen, and the shell after it.
        {"shell\x1b[?1049h\x1b[2J\x1b[Hvim", "vim|||"},
        {"shell\x1b[?1049h\x1b[2J\x1b[Hvim\x1b[?1049l>", "shell>|||"},
    };
    for (const auto& [bytes, rows] : cases) {
        TerminalScreen screen(10, 4);
        screen.feed(bytes);
        CHECK(rowsOf(screen) == rows);
    }
}

TEST("a letter in a terminal has the look and the colors that its program chose") {
    TerminalScreen screen(10, 1);
    screen.feed("\x1b[1;2;3;4;7;9;31;104ma\x1b[22;23;24;27;29;39;49mb\x1b[38;5;208;48;2;255;128;0mc\x1b[0;91;58;5;31md\x1b[44m\x1b[K");
    const std::vector<TerminalCell>& cells = screen.line(0);
    REQUIRE(cells.size() == 10);

    constexpr uint32_t ALL = TerminalCell::BOLD | TerminalCell::DIM | TerminalCell::ITALIC | TerminalCell::UNDERLINED | TerminalCell::STRUCK | TerminalCell::REVERSED;
    CHECK(cells[0].look == ALL);
    CHECK(cells[0].ink == 2);
    CHECK(cells[0].ground == 13);
    CHECK(cells[1].look == 0);
    CHECK(cells[1].ink == 0);
    CHECK(cells[1].ground == 0);
    // Number 208 is FF8700. Each part keeps five of its bits.
    CHECK(TerminalCell::rgb(cells[2].ink) == 0xFF8400);
    CHECK(TerminalCell::rgb(cells[2].ground) == 0xFF8400);
    // The color of a line, which none has here, is not one of the letter.
    CHECK(cells[3].ink == 10);
    CHECK(cells[3].ground == 0);
    // What is erased takes the color of the ground.
    CHECK(cells[9].ground == 5);
    // A wide letter has its look in both of its places.
    screen.feed("\r\x1b[0;7m\u65E5");
    CHECK(cells[1].look == (TerminalCell::REVERSED | TerminalCell::HALF));
}

TEST("no bytes and no size end the editor's terminal, and bytes that come in pieces show what they show in one") {
    const std::vector<std::string> parts = {
        "\x1b[", "\x1b]", "\x1b", "\x1bP", "\x07", "\x1b\\", ";", "?", "h", "l", "m", "r", "H", "J", "K", "@", "P", "L", "M", "S", "T", "X", "b", "0", "2", "7", "-1",
        "99999999999999999999", "\x1b[38;2;", "\x1b[?1049h", "\x1b[?1049l", "\x1b[?7l", "\x1b[42m", "\x1b[2;4r", "\x1b[3J", "\x1b" "7", "\x1b" "8", "\x1bM", "\x1b" "c", "\x1b(0",
        "\r", "\n", "\b", "\t", "\u65E5\u672C", "\U0001F468\u200D\U0001F469", "\u0301", "a longer line of plain text",
        "\x1b[1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1m",
    };
    for (unsigned seed = 1; seed <= 150; ++seed) {
        std::mt19937 random(seed);
        const auto below = [&](size_t end) { return random() % end; };
        const auto size  = [&](size_t end) { return static_cast<int>(below(end)); };
        TerminalScreen whole(size(40), size(20));
        TerminalScreen cut = whole;
        for (int round = 0; round < 10; ++round) {
            std::string bytes;
            for (size_t left = below(80); left > 0; --left) bytes += below(8) == 0 ? std::string(1, static_cast<char>(random())) : parts[below(parts.size())];
            whole.feed(bytes);
            for (size_t at = 0, length = 0; at < bytes.size(); at += length) {
                length = 1 + below(5);
                cut.feed(std::string_view(bytes).substr(at, length));
            }
            REQUIRE(alike(whole, cut));
            const TerminalPlace cursor = whole.cursor();
            REQUIRE(cursor.line < whole.endLine());
            REQUIRE(cursor.line + static_cast<size_t>(whole.rows()) >= whole.endLine());
            REQUIRE(cursor.column < whole.columns());
            const int columns = size(40);
            const int rows    = size(20);
            whole.resize(columns, rows);
            cut.resize(columns, rows);
        }
    }
    // A command or a message that never ends is not waited for.
    for (const char* begun : {"\x1b[", "\x1b]0;"}) {
        TerminalScreen screen(10, 4);
        screen.feed(begun);
        for (int byte = 0; byte < 300'000; ++byte) screen.feed("1");
        CHECK(rowsOf(screen).find('1') != std::string::npos);
        CHECK(screen.drainMessages().empty());
    }
}

TEST("a terminal holds its newest lines, each under its own number, and a smaller window loses none") {
    TerminalScreen screen(12, 6);
    constexpr size_t COUNT = TerminalScreen::MAX_ABOVE + 500;
    for (size_t line = 0; line < COUNT; ++line) screen.feed(std::to_string(line) + (line + 1 < COUNT ? "\r\n" : ""));
    CHECK(screen.endLine() == COUNT);
    CHECK(screen.endLine() - screen.firstLine() == TerminalScreen::MAX_ABOVE + 6);
    for (size_t line = screen.firstLine(); line < screen.endLine(); ++line) REQUIRE(screen.text({line, 0}, {line, 12}) == std::to_string(line));

    const std::string before = allOf(screen);
    screen.resize(3, 2);
    screen.resize(12, 6);
    CHECK(allOf(screen) == before);

    // A program that clears takes them all.
    screen.feed("\x1b[H\x1b[2J\x1b[3J");
    CHECK(allOf(screen).empty());
}

TEST("text is copied from a terminal as it was written") {
    TerminalScreen screen(10, 4);
    screen.feed("a line that is too long  \r\n\r\n  \u65E5\u672C  ");
    // The screen broke the first line twice.
    CHECK(allOf(screen) == "a line that is too long\n\n  \u65E5\u672C");
    CHECK(screen.text({0, 2}, {1, 4}) == "line that is");
}

TEST("keys and a pasted text give a program what it takes from a terminal, and no text ends its own paste") {
    constexpr TerminalMods NONE;
    constexpr TerminalMods SHIFT{true, false, false};
    constexpr TerminalMods CTRL{false, true, false};
    constexpr TerminalMods ALT{false, false, true};
    const struct {
        TerminalKey  key;
        TerminalMods mods;
        std::string  bytes;
    } cases[] = {
        {TerminalKey::Enter, NONE, "\r"},       {TerminalKey::Enter, SHIFT, "\n"},          {TerminalKey::Enter, ALT, "\n"},
        {TerminalKey::Tab, NONE, "\t"},         {TerminalKey::Tab, SHIFT, "\x1b[Z"},        {TerminalKey::Escape, NONE, "\x1b"},
        {TerminalKey::Backspace, NONE, "\x7f"}, {TerminalKey::Backspace, CTRL, "\x1b\x7f"}, {TerminalKey::Delete, NONE, "\x1b[3~"},
        {TerminalKey::Up, NONE, "\x1b[A"},      {TerminalKey::Left, CTRL, "\x1b[1;5D"},     {TerminalKey::PageDown, NONE, "\x1b[6~"},
        {TerminalKey::Home, NONE, "\x1b[H"},    {TerminalKey::End, SHIFT, "\x1b[1;2F"},     {TerminalKey::Insert, NONE, "\x1b[2~"},
        {TerminalKey::F1, NONE, "\x1bOP"},      {TerminalKey::F5, NONE, "\x1b[15~"},        {TerminalKey::F12, ALT, "\x1b[24;3~"},
    };
    TerminalScreen screen(10, 4);
    for (const auto& [key, mods, bytes] : cases) CHECK(screen.pressed(key, mods) == bytes);
    CHECK(TerminalScreen::pressed(U'\u0436', NONE) == "\u0436");
    CHECK(TerminalScreen::pressed(U'c', CTRL) == "\x03");
    CHECK(TerminalScreen::pressed(U'b', ALT) == "\x1b" "b");

    const std::string text = "one\r\ntwo\t\x1b[201~three";
    CHECK(screen.pasted(text) == "onetwo[201~three");
    screen.feed("\x1b[?1h\x1b[?2004h");
    CHECK(screen.pressed(TerminalKey::Up, NONE) == "\x1bOA");
    CHECK(screen.pasted(text) == "\x1b[200~one\rtwo\t[201~three\x1b[201~");
}

#if !defined(_WIN32)

namespace {

// A panel with a terminal in it, and one with a button beside it. A script of /bin/sh runs there, which gets each key as it is pressed.
struct Window {
    Pointer      pointer;
    Terminal     terminal;
    TerminalView view;
    int          presses = 0;
    glm::vec2    button{};
    glm::vec2    nothing{};  ///< An empty place below it.

    explicit Window(const std::string& script) : terminal({"/bin/sh", {"-c", "stty raw -echo; " + script}, "/", {}}) {}

    void frame() {
        terminal.update();
        pointer.frame([this] {
            ImGui::SetNextWindowPos({900.0f, 0.0f});
            ImGui::SetNextWindowSize({300.0f, 700.0f});
            ImGui::Begin("Another");
            if (ImGui::Button("Press")) ++presses;
            const ImRect at(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
            button  = {at.GetCenter().x, at.GetCenter().y};
            nothing = {at.GetCenter().x, at.Max.y + 100.0f};
            ImGui::End();
            ImGui::SetNextWindowPos({0.0f, 0.0f});
            ImGui::SetNextWindowSize({900.0f, 700.0f});
            ImGui::Begin("Terminal");
            view.draw(terminal);
            ImGui::End();
        });
    }

    // Each draws a frame, and says whether the terminal shows @p words, or holds so many lines, by now.
    bool shows(const std::string& words) {
        frame();
        return allOf(terminal.screen()).find(words) != std::string::npos;
    }

    bool holds(size_t lines) {
        frame();
        return terminal.screen().endLine() == lines;
    }

    static std::string copied() { return ImGui::GetClipboardText(); }

    // The key stays down for @p frames, of which sixty are a second.
    void press(ImGuiKey key, ImGuiKey with = ImGuiKey_None, int frames = 1) {
        if (with != ImGuiKey_None) pointer.key(with, true);
        pointer.key(key, true);
        for (int held = 0; held < frames; ++held) frame();
        pointer.key(key, false);
        if (with != ImGuiKey_None) pointer.key(with, false);
        frame();
    }

    void click(const glm::vec2& at) { drag(at, at); }

    void drag(const glm::vec2& from, const glm::vec2& to) {
        pointer.moveTo(from);
        frame();
        pointer.button(true);
        frame();
        pointer.moveTo(to);
        frame();
        pointer.button(false);
        frame();
    }

    // Where a letter was drawn last.
    glm::vec2 placeOf(size_t line, int column) const {
        const auto isScreen = [](const ImGuiWindow* window) { return std::string(window->Name).find("##screen") != std::string::npos; };
        const ImVector<ImGuiWindow*>& windows = ImGui::GetCurrentContext()->Windows;
        const ImGuiWindow* screen = *std::find_if(windows.begin(), windows.end(), isScreen);
        const ImVec2 cell(ImGui::CalcTextSize("0").x, ImGui::GetFontSize());
        const size_t row = line - terminal.screen().firstLine();
        return {screen->ContentRegionRect.Min.x + static_cast<float>(column) * cell.x, screen->ContentRegionRect.Min.y + (static_cast<float>(row) + 0.5f) * cell.y};
    }
};

} // namespace

TEST("what a person types goes to the program in a terminal once and in order, no key of the editor's runs meanwhile, and a click elsewhere gives the keyboard back") {
    // It writes down each key that it gets.
    Window window("printf ready:; exec cat -v");
    WAIT_FOR(window.shows("ready:"));
    ImGui::SetClipboardText("a text");

    ImGui::GetIO().AddInputCharactersUTF8("hi \u0436");
    window.press(ImGuiKey_Enter);
    window.press(ImGuiKey_UpArrow);
    window.press(ImGuiKey_F5);
    window.press(ImGuiKey_C, ImGuiMod_Ctrl);
    // Ctrl+Z would stop a program that no shell is behind.
    window.press(ImGuiKey_Z, ImGuiMod_Ctrl);
    window.press(ImGuiKey_V, ImGuiMod_Ctrl);
    WAIT_FOR(window.shows("a text"));
    CHECK(allOf(window.terminal.screen()) == "ready:hi M-PM-6^M^[[A^[[15~^C^_a text");
    CHECK(ImGui::GetIO().WantTextInput);

    window.click(window.button);
    CHECK(window.presses == 1);
    for (const glm::vec2& elsewhere : {window.button, window.nothing}) {
        window.click(elsewhere);
        CHECK(!ImGui::GetIO().WantTextInput);
        ImGui::GetIO().AddInputCharactersUTF8("no");
        window.frame();
        window.click(window.placeOf(2, 2));
        CHECK(ImGui::GetIO().WantTextInput);
    }
    // A key that closes a dialog gives the terminal the keyboard back in the same frame, and is not for the terminal.
    window.click(window.button);
    ImGui::SetWindowFocus("Terminal");
    window.press(ImGuiKey_Enter);
    ImGui::GetIO().AddInputCharactersUTF8("yes");
    WAIT_FOR(window.shows("yes"));
    CHECK(allOf(window.terminal.screen()).find("a textyes") != std::string::npos);
}

TEST("a key that is held in a terminal goes on only if it moves or deletes, keys of one slow frame go out as they were pressed, and signs that need Ctrl and Alt are no commands") {
    Window window("printf ready:; exec cat -v");
    WAIT_FOR(window.shows("ready:"));
    window.drag(window.placeOf(0, 0), window.placeOf(0, 5));
    window.press(ImGuiKey_C, ImGuiMod_Ctrl, 60);
    CHECK(window.copied() == "ready");
    window.press(ImGuiKey_Enter, ImGuiKey_None, 60);
    // Both in one frame, the second of each pair first.
    window.press(ImGuiKey_Enter, ImGuiKey_DownArrow);
    window.press(ImGuiKey_UpArrow, ImGuiKey_Enter);

    window.pointer.key(ImGuiMod_Alt, true);
    window.pointer.key(ImGuiKey_LeftAlt, true);
    ImGui::GetIO().AddInputCharactersUTF8("@");
    window.press(ImGuiKey_Q, ImGuiMod_Ctrl);
    window.pointer.key(ImGuiKey_LeftAlt, false);
    window.pointer.key(ImGuiMod_Alt, false);

    window.press(ImGuiKey_LeftArrow, ImGuiKey_None, 60);
    WAIT_FOR(window.shows("^[[D^[[D"));
    CHECK(allOf(window.terminal.screen()).rfind("ready:^M^[[B^M^M^[[A@^[[D^[[D", 0) == 0);
}

TEST("what a person selects in a terminal is what is copied, though new lines came, and its program fills the clipboard only while they type there") {
    // So many lines that the oldest are gone. Then it copies "hello" at each key, and begins a new line.
    constexpr size_t EMPTY = TerminalScreen::MAX_ABOVE + 500;
    Window window("yes '' | head -n " + std::to_string(EMPTY) + R"(; printf 'first line\r\nsecond line'; while key=$(dd bs=1 count=1 2>/dev/null); do printf '\r\ndone\033]52;c;aGVsbG8=\007'; done)");
    WAIT_FOR(window.shows("second line"));
    window.frame();
    window.drag(window.placeOf(EMPTY, 6), window.placeOf(EMPTY + 1, 6));
    window.terminal.write(std::string(80, 'k'));
    WAIT_FOR(window.holds(EMPTY + 82));
    ImGui::SetClipboardText("");
    window.press(ImGuiKey_C, ImGuiMod_Ctrl);
    CHECK(window.copied() == "line\nsecond");

    // Nothing is selected any more, so this one goes to the program.
    window.press(ImGuiKey_C, ImGuiMod_Ctrl);
    WAIT_FOR(window.holds(EMPTY + 83));
    WAIT_FOR(window.copied() == "hello");

    window.click(window.button);
    ImGui::SetClipboardText("mine");
    window.terminal.write("k");
    WAIT_FOR(window.holds(EMPTY + 84));
    CHECK(window.copied() == "mine");
}

TEST("a program that asks its terminal what it is gets its answer, but none while it does not read, and hears nothing of the clipboard or of the terminal that the editor was started from") {
    setenv("TERM_PROGRAM", "another", 1);
    Window window(R"(printf "$TERM[$TERM_PROGRAM][$FORCE_HYPERLINK]"; printf '\033[c\033[6n\033]52;c;?\007\033]11;?\007'; exec cat -v)");
    WAIT_FOR(window.shows("rgb:"));
    CHECK(allOf(window.terminal.screen()) == R"(xterm-256color[][0]^[[?62;22;52c^[[1;20R^[]11;rgb:0c0c/0d0d/1010^[\)");

    // It asks 200,000 times, each for an answer of four bytes, and then counts what is there to read.
    Terminal asking({"/bin/sh", {"-c", "stty raw -echo; yes '\x1b[5n' | head -n 200000; timeout --foreground 0.1 cat | wc -c"}, "/", {}});
    WAIT_FOR(!asking.update() && !asking.running());
    const std::string shown = allOf(asking.screen());
    const int bytes = std::atoi(shown.c_str() + shown.find_last_of('\n') + 1);
    CHECK(bytes > 0);
    CHECK(bytes < 200'000);
}

TEST("a program that never stops writing holds no frame, what one frame has no time for comes in the next, and a program that cannot be started says why") {
    // Each of these colors the whole screen twice.
    Terminal busy({"/bin/sh", {"-c", "exec yes '\x1b[41m\x1b[2J\x1b[44m\x1b[2J'"}, "/", {}});
    busy.resize(250, 100);
    for (int frame = 0; frame < 10; ++frame) WAIT_FOR(busy.update());
    CHECK(busy.running());

    constexpr size_t LINES = 9000;
    Terminal lines({"/bin/sh", {"-c", "seq -f '%.0f\x1b[44m\x1b[K\x1b[0m' " + std::to_string(LINES)}, "/", {}});
    WAIT_FOR(!lines.update() && !lines.running());
    for (size_t line = 0; line < LINES; ++line) REQUIRE(lines.screen().text({line, 0}, {line, 10}) == std::to_string(line + 1));

    const Terminal missing({"/no/such/program", {}, "/", {}});
    CHECK(!missing.running());
    CHECK(allOf(missing.screen()).find("/no/such/program") != std::string::npos);
}

#endif

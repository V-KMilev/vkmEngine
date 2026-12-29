#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace Vkm::Engine {

/**
 * @brief One place of a terminal: a letter, and how it looks.
 *
 * It has 8 bytes, as a terminal holds a million of them. TerminalCell{} is an empty place.
 */
struct TerminalCell {
    static constexpr uint32_t BOLD       = 1;   ///< A bit of look, as the next ones are.
    static constexpr uint32_t DIM        = 2;
    static constexpr uint32_t ITALIC     = 4;
    static constexpr uint32_t UNDERLINED = 8;
    static constexpr uint32_t STRUCK     = 16;
    static constexpr uint32_t REVERSED   = 32;  ///< The two colors change places.
    static constexpr uint32_t HALF       = 64;  ///< No letter stands here, but the second half of the one before, which is a wide one.

    static constexpr uint16_t MIXED = 0x8000;  ///< The bit of a color that has no name.

    uint32_t letter : 21;  ///< A codepoint, or 0 where nothing is written.
    uint32_t look   : 11;
    uint16_t ink;     ///< The color as the program named it: 0 is the terminal's own, 1 to 16 are the sixteen that have a name, and any other is MIXED with five bits each of red, green and blue.
    uint16_t ground;  ///< The color behind the letter, named as ink is.

    /// The red, green and blue of a color that is MIXED, as 0xRRGGBB.
    static constexpr uint32_t rgb(uint16_t color) {
        const auto eightBits = [](uint32_t part) { return part << 3 | part >> 2; };
        return eightBits(color >> 10 & 31) << 16 | eightBits(color >> 5 & 31) << 8 | eightBits(color & 31);
    }
};

/// Where a letter stands in a terminal.
struct TerminalPlace {
    size_t line   = 0;  ///< Counted from the first line that the terminal ever had, so that a line keeps its number while older ones go.
    int    column = 0;

    bool operator==(const TerminalPlace& other) const { return line == other.line && column == other.column; }
    bool operator<(const TerminalPlace& other) const { return line == other.line ? column < other.column : line < other.line; }
};

/// The keys that write no letter.
enum class TerminalKey : uint8_t {
    Enter, Tab, Backspace, Escape, Up, Down, Right, Left, Home, End, Insert, Delete, PageUp, PageDown,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12, Count
};

/// The keys that are held while another one is pressed.
struct TerminalMods {
    bool shift = false;
    bool ctrl  = false;
    bool alt   = false;
};

/**
 * @brief What a terminal shows: the letters in their places, made from what its program writes.
 *
 * It understands what programs write to an xterm, and leaves out what it does not know. It starts nothing and reads no clock: who holds it carries the bytes both ways.
 *
 * All lines stand in one list: first those that went off the top, MAX_ABOVE at most, then the rows of the screen.
 */
class TerminalScreen {
    public:
        static constexpr size_t MAX_ABOVE = 10'000;  ///< Of the lines that went off the top. An older one goes for good.

    public:
        /// Begin with an empty screen of this size, as resize() takes it.
        TerminalScreen(int columns, int rows);
        ~TerminalScreen() = default;

        TerminalScreen(const TerminalScreen& other) = default;
        TerminalScreen& operator=(const TerminalScreen& other) = default;

        TerminalScreen(TerminalScreen && other) = default;
        TerminalScreen& operator=(TerminalScreen && other) = default;

    public:
        /**
         * @brief Read what the program wrote.
         *
         * @param bytes They may end in the middle of a letter or of a command, and the next call goes on there.
         */
        void feed(std::string_view bytes);

        /**
         * @brief Give the screen another size, of 2 columns and 1 row at least.
         *
         * No line is broken anew, as a program draws itself again when it hears of the size. A higher screen takes lines back from above, but on Windows it gets empty rows below.
         */
        void resize(int columns, int rows);

        /// What the program is to be told since the last call, such as where the cursor stands, when it asked for that.
        std::string drainAnswers();

        /// What the program said to the terminal itself since the last call, each with the number that says what about: "0;title", "52;c;copied text in Base64".
        std::vector<std::string> drainMessages();

        /// What the program is to be sent for a key.
        std::string pressed(TerminalKey key, TerminalMods mods) const;

        /// What the program is to be sent for a letter, which with Ctrl is one from @ to _ or from a to z.
        static std::string pressed(char32_t letter, TerminalMods mods);

        /**
         * @brief What the program is to be sent for a text that is pasted.
         *
         * Control letters are left out, so that no text can end the paste and go on as typed. Without its marks, which the program has to ask for, line ends and tabs go too.
         */
        std::string pasted(std::string_view text) const;

        /**
         * @brief The text between two places, the second not included.
         *
         * A line that the screen broke is whole again, and lines that are not held any more are left out.
         */
        std::string text(TerminalPlace from, TerminalPlace to) const;

    public:
        int columns() const { return m_columns; }
        int rows() const { return m_rows; }

        /// The number of the oldest line that is held.
        size_t firstLine() const { return m_page.dropped; }

        /// The number after the last line's, so that the rows of the screen are the rows() lines before it.
        size_t endLine() const { return m_page.dropped + m_page.lines.size(); }

        /// The places of the line @p line, up to the last one that was written, which may be past columns().
        const std::vector<TerminalCell>& line(size_t line) const { return m_page.lines[line - m_page.dropped].cells; }

        TerminalPlace cursor() const;
        bool cursorShown() const { return m_showsCursor; }

    private:
        struct Line {
            std::vector<TerminalCell> cells;           ///< Up to the last place that is not empty.
            bool                      goesOn = false;  ///< Whether the next line is the rest of this one, which was too long.
        };

        struct Cursor {
            int          row        = 0;
            int          column     = 0;      ///< columns() after a letter in the last place: the next one goes into the next line.
            TerminalCell pen        = {};     ///< How the next letter looks.
            bool         drawsLines = false;  ///< Whether small letters stand for the parts of a frame.
        };

        /// The lines, and where the program writes into them.
        struct Page {
            std::deque<Line> lines;
            size_t           dropped = 0;  ///< How many older lines went for good.
            Cursor           cursor;
            Cursor           saved;
        };

    private:
        // Each reads the command that @p bytes begin with. It gives the length, or 0 when the end has yet to come.
        size_t readCommand(std::string_view bytes);
        size_t readControl(std::string_view bytes);
        size_t readMessage(std::string_view bytes);

        void obeyLetter(char letter);
        void obeyEscape(char what);
        void obeyControl(std::string_view given, char what);
        void setMode(int mode, bool on);
        void setPen(const std::vector<int>& numbers);

        void write(char32_t letter);
        void moveTo(int row, int column);
        void feedLine();
        void erase(int row, int from, int to);
        void insertLetters(int count);
        void removeLetters(int count);
        void scrollUp(int top, int count);
        void scrollDown(int top, int count);
        void setScrollRows(int first, int last);
        void fit(Page& page, int rows, bool fullScreen) const;

        /// The row @p row of the screen, whose rows are the last lines of the list.
        std::deque<Line>::iterator at(int row) { return m_page.lines.end() - m_rows + row; }

        // What stands where something was erased: a place, and a whole line. They have the color that the program chose for the ground.
        TerminalCell blank() const { return {0, 0, 0, m_page.cursor.pen.ground}; }
        Line blankLine() const { return {std::vector<TerminalCell>(blank().ground == 0 ? 0 : static_cast<size_t>(m_columns), blank())}; }

    private:
        int  m_columns         = 0;
        int  m_rows            = 0;
        int  m_top             = 0;      ///< The first row of those that scroll.
        int  m_bottom          = 0;      ///< The last one.
        bool m_fullScreen      = false;
        bool m_showsCursor     = true;
        bool m_wraps           = true;   ///< Whether a letter past the last place goes into the next line.
        bool m_applicationKeys = false;  ///< Whether the program wants the arrow keys in their second spelling.
        bool m_marksPaste      = false;  ///< Whether the program wants to know where a paste begins and ends.

        Page                     m_page;
        Page                     m_covered;         ///< The page below, while a program has the full screen.
        char32_t                 m_lastLetter = 0;  ///< For the command that repeats it, and for a sign that is joined to it.
        std::string              m_unread;          ///< The start of a letter or a command whose end has yet to come.
        size_t                   m_searched   = 0;  ///< How far m_unread was searched for the end of a message, so that a long one is not searched again with each piece.
        std::string              m_answers;
        std::vector<std::string> m_messages;
};

} // namespace Vkm::Engine

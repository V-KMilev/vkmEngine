#pragma once

#include <cstddef>

#include <imgui.h>

#include "terminal/terminal_screen.h"

namespace Vkm::Engine {

class Terminal;

/**
 * @brief One terminal as it is drawn: its letters, what is selected in them, and how far it is scrolled up.
 *
 * It has the keyboard while its window has the focus. The keys then go to its program and none to the editor, as in a text field. A click elsewhere takes the keyboard away, and so does Ctrl+Tab.
 *
 * Begin a new one for another terminal.
 */
class TerminalView {
    public:
        TerminalView() = default;
        ~TerminalView() = default;

        TerminalView(const TerminalView& other) = default;
        TerminalView& operator=(const TerminalView& other) = default;

        TerminalView(TerminalView && other) = default;
        TerminalView& operator=(TerminalView && other) = default;

    public:
        /// Draw the terminal in the room that is left, in as many columns and rows as that holds, and pass it the keys and the mouse.
        void draw(Terminal& terminal);

    private:
        /// Where the letters stand, in screen pixels.
        struct Grid {
            ImVec2 at;         ///< The top left corner of the first line, which is above the window when that is scrolled down.
            ImVec2 cell;       ///< The room of one letter: whole pixels, so that the letters of two lines stand under each other.
            size_t first = 0;  ///< The number of the first line.
        };

    private:
        void drawScreen(Terminal& terminal);

        /// Give the terminal the size of the window, and return the height that is left below its rows.
        float fit(Terminal& terminal, ImVec2 cell) const;

        /// Pass on the mouse, and the keys while the terminal has them, and return whether it has.
        bool passInput(Terminal& terminal, const Grid& grid);
        void passKeys(Terminal& terminal, ImGuiID id);

        /// Select what the left button is dragged over.
        void select(TerminalPlace under);
        bool selected() const { return !(m_from == m_to); }

        void copy(const Terminal& terminal);
        void paste(Terminal& terminal);

        void drawLine(const TerminalScreen& screen, const Grid& grid, size_t line) const;
        void drawCursor(const TerminalScreen& screen, const Grid& grid, bool typing) const;

    private:
        TerminalPlace m_from;          ///< Where the selection was begun.
        TerminalPlace m_to;            ///< Where it was dragged to. The letter there is not in it.
        size_t        m_first = 0;     ///< TerminalScreen::firstLine() when it was last drawn.
        bool          m_toEnd = true;  ///< Whether it scrolls to the newest line, as after a key. It stays there until somebody scrolls up.
};

} // namespace Vkm::Engine

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "vkm_platform/process/terminal_process.h"

#include "terminal/terminal_screen.h"

namespace Vkm::Engine {

/// What a terminal runs.
struct TerminalProgram {
    std::filesystem::path    program;  ///< Its whole path, as no folder is searched for a name.
    std::vector<std::string> args;
    std::filesystem::path    folder;   ///< Where it works.

    std::vector<std::pair<std::string, std::string>> environment;  ///< Variables that differ for it from the editor's own. An empty value takes one out.
};

/**
 * @brief A program that runs in a terminal of the editor, and what that terminal shows.
 *
 * TerminalView draws it and passes on the keys.
 */
class Terminal {
    public:
        static constexpr uint32_t GROUND = 0x0C0D10;  ///< The color behind letters that ask for no other, as 0xRRGGBB. A program can ask for it, and picks its own by it.

    public:
        /// Start the program, or show why it does not start.
        explicit Terminal(const TerminalProgram& program);

        /// Ends the program and waits for it, up to two seconds, which no frame may do.
        ~Terminal() = default;

        Terminal(const Terminal& other) = delete;
        Terminal& operator=(const Terminal& other) = delete;

        Terminal(Terminal && other) = delete;
        Terminal& operator=(Terminal && other) = delete;

    public:
        /**
         * @brief Read what the program wrote, and send what is still to be typed.
         *
         * Call it once a frame, shown or not, as a program that nobody reads stands still. It takes about 2 ms at most, and leaves the rest for the next frame.
         *
         * @return Whether the program wrote something.
         */
        bool update();

        /// Press a key that writes no letter.
        void press(TerminalKey key, TerminalMods mods) { m_process.write(m_screen.pressed(key, mods)); }

        /// Press the key of a letter, which with Ctrl is one from @ to _ or from a to z.
        void type(char32_t letter, TerminalMods mods) { m_process.write(m_screen.pressed(letter, mods)); }

        /// Paste a text, of which the program is told where it begins and ends when it wants to know.
        void paste(std::string_view text) { m_process.write(m_screen.pasted(text)); }

        /// Send the program the bytes of keys, as they are.
        void write(std::string_view keys) { m_process.write(keys); }

        /// Give the screen another size, as TerminalScreen::resize() takes it, and tell the program.
        void resize(int columns, int rows);

        const TerminalScreen& screen() const { return m_screen; }

        /// The text that the program put into the clipboard in the last update(), or nothing: it gets there only if the caller puts it there.
        const std::string& copied() const { return m_copied; }

        /// Whether the program runs, or wrote something that update() has yet to show.
        bool running() const { return m_process.running() || !m_unread.empty(); }

        /// How the program ended, as Platform::TerminalProcess::exitCode() has it.
        int exitCode() const { return m_process.exitCode(); }

    private:
        /// Carry out what the program said to the terminal itself, and return what it is to be told.
        std::string obey(const std::string& message);

    private:
        TerminalScreen            m_screen;
        Platform::TerminalProcess m_process;
        std::string               m_unread;  ///< What the program wrote, and the last frame had no time for.
        std::string               m_copied;
};

} // namespace Vkm::Engine

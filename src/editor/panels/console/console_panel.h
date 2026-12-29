#pragma once

#include <array>
#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "console_view.h"
#include "panels/console/log_tail.h"

namespace Vkm::Engine {

class BuildController;
class EngineErrorLog;

/**
 * @brief The Console window: the log of this run, the errors that the project caused, and the build.
 */
class ConsolePanel {
    public:
        ConsolePanel();
        ~ConsolePanel() = default;

        ConsolePanel(const ConsolePanel& other) = delete;
        ConsolePanel& operator=(const ConsolePanel& other) = delete;

        ConsolePanel(ConsolePanel && other) = delete;
        ConsolePanel& operator=(ConsolePanel && other) = delete;

    public:
        /**
         * @brief Read what was logged since the last frame.
         *
         * Call it in every frame, also when the panel is not drawn.
         */
        void poll() { m_tail.poll(); }

        /// Switch to @p view.
        void show(ConsoleView view) { m_view = view; }

        /**
         * @brief Whether the list of the Log view had the keyboard and a selected line when it was last drawn.
         *
         * Ctrl+C copies the line then.
         */
        bool ownsKeys() const { return m_ownsKeys; }

        /// How many of the lines that are held are warnings.
        size_t warnings() const { return m_tail.counts()[static_cast<size_t>(Log::Level::Warning)]; }

        /**
         * @brief Draw the content of the window.
         *
         * @param errors The Errors view lists them, and its Clear button removes them.
         * @param build  The Build view shows it, and can stop it.
         */
        void draw(EngineErrorLog& errors, BuildController& build);

        /**
         * @brief Draw the Build view: the command, how it ended, its output, and a Stop button.
         *
         * @param build The build to show and to stop.
         */
        void drawBuild(BuildController& build);

    private:
        static constexpr size_t NONE = std::numeric_limits<size_t>::max();  ///< The value of m_selected when no line is selected.

    private:
        /// Draw the Log view.
        void drawLog();

        /// Draw the bar above the log: the search field and the buttons.
        void drawLogBar();

        /// Drop the lines that are held, with the selection of one.
        void clearLog();
        void drawLevelChips();

        /**
         * @brief Draw the list of the lines that are shown.
         *
         * While it is scrolled to its end, it follows new lines.
         *
         * @param selected The selected line, or null. Room is left under the list for its details.
         * @return The bottom right corner of the list, in screen pixels. Empty when the list was not drawn.
         */
        std::optional<ImVec2> drawLines(const LogLine* selected);

        /// Draw one row of the list: the line at @p index of the log.
        void drawLine(const LogLine& line, size_t index);

        /// Handle the keys while the list has the keyboard: Up and Down move the selection, and Ctrl+C copies the selected line.
        void selectWithKeys(const LogLine& selected);

        /// Draw the whole text of the selected line, under the list.
        void drawDetail(const LogLine& selected);

        /**
         * @brief Draw a button near @p corner that says that @p count lines arrived while the list was scrolled up.
         *
         * A click scrolls down to them.
         */
        void drawUnseen(ImVec2 corner, size_t count);
        void drawErrors(EngineErrorLog& errors);

        /// Add the lines that came to m_visible, or fill it again when the levels shown or the search have changed.
        void filterLines();

        /// How many of the listed lines came after the list was last at its end.
        size_t unseenLines() const;


    private:
        LogTail m_tail;

        std::array<bool, static_cast<size_t>(Log::Level::Count)> m_shown{};  ///< By level.
        std::vector<size_t>                                      m_visible;  ///< Indices into the log, the oldest first.

        // What m_visible was made from.
        size_t      m_filtered       = 0;  ///< How many lines of the log.
        uint32_t    m_filteredLevels = 0;
        std::string m_filteredSearch;

        size_t m_selected = NONE;   ///< The index of the selected line in the log.
        bool   m_ownsKeys = false;

        char        m_search[128] = {};
        bool        m_toEnd       = false;    ///< Whether to scroll to the newest line in the next frame.
        float       m_end         = FLT_MAX;  ///< Where the list stood when it was last at its end. FLT_MAX while the user reads further up.
        size_t      m_seen        = 0;        ///< The index of the first line that came after the list was last at its end.
        uint32_t    m_buildRuns   = 0;        ///< BuildController::runs when the Build view was last drawn.
        ConsoleView m_view        = ConsoleView::Log;
};

} // namespace Vkm::Engine

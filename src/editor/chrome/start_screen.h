#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <imgui.h>

#include "io/project/roots.h"

namespace Vkm::Engine {

struct EditorContext;
class EditorRenderHooks;

/**
 * @brief The page the editor shows when no project is open: the examples to start from, then the user's recent projects.
 *
 * A click on an example makes a copy of it through the New Project dialog, so the original stays as it was shipped.
 */
class StartScreen {
    public:
        static constexpr const char* GALLERY = "gallery.txt";  ///< In the examples' folder: their order, one folder name on each line. Examples it does not name come after, sorted by name.

    public:
        /// Make a start screen for the examples in the folder @p examples.
        explicit StartScreen(std::filesystem::path examples = Roots::examples());
        ~StartScreen() = default;

        StartScreen(const StartScreen& other) = delete;
        StartScreen& operator=(const StartScreen& other) = delete;

        StartScreen(StartScreen && other) = delete;
        StartScreen& operator=(StartScreen && other) = delete;

    public:
        /**
         * @brief Draw the page into the current window, in the room that is left in it.
         *
         * @param ec Holds the recent projects, and takes the request to open or make one.
         */
        void draw(EditorContext& ec);

        /**
         * @brief The size of the panel that holds the page.
         *
         * It is as tall as @p page, up to its full height, and never larger than the window.
         *
         * @param room The size of the window's content region, in screen pixels.
         * @param page The height of the page when it was last drawn, with its padding. 0 before the first draw, which gives the full height.
         * @return The panel's width and height, in screen pixels.
         */
        static ImVec2 hubSize(ImVec2 room, float page);

        /// The height of a row in either list, in screen pixels.
        static float rowHeight();

    private:
        /**
         * @brief Draws the items of a row's menu, inside its popup.
         *
         * Empty for a row without a menu.
         */
        using RowMenu = std::function<void()>;

        /// One example or project, with what its row shows.
        struct Entry {
            std::string root;               ///< Its folder, spelled as it is stored and shown.
            std::string name;               ///< Project::name, or the folder's name when there is none.
            std::string description;        ///< For an example, the first line of text in its README. Empty for a user's project.
            std::string engineVersion;
            std::string icon;               ///< The full path of Project::icon. Empty when the project names none.
            bool        iconThere = false;  ///< Whether the icon's file exists. For a recent project, as it was at m_seenAt.
            bool        missing   = false;  ///< Whether its folder held no project at m_seenAt.
            std::string opened;             ///< When it was last opened, as text.
        };

        /**
         * @brief Read the recent projects again when their list has changed.
         *
         * @param roots The list this frame, as folders.
         */
        void syncRecent(const std::vector<std::string>& roots);

        /// Look at the folders of the recent projects again, at most every EditorCook::LOOK_INTERVAL.
        void lookAtRecent();

        /// Read the examples that come with the engine, once in a run of the editor.
        void scanExamples();

        /// Draw the background behind the page.
        static void drawBackdrop();

        /**
         * @brief Draw the panel and the page in it, and measure the page for the next frame (m_pageHeight).
         *
         * @param ec The editor context.
         */
        void drawHub(EditorContext& ec);

        /**
         * @brief Draw the icon of @p entry as a square with rounded corners.
         *
         * One without an icon file shows the first letter of its name.
         *
         * @param hooks The render hooks, which load the icon's picture.
         * @param entry The example or the project.
         * @param min   The top left corner of the icon, in screen pixels.
         * @param side  The side of the square, in screen pixels.
         */
        static void drawIcon(EditorRenderHooks& hooks, const Entry& entry, ImVec2 min, float side);

        /**
         * @brief Draw the header: the engine's mark, name and version, and the Open and New Project buttons.
         *
         * @param ec Supplies the render hooks that load the mark, and takes the buttons' requests.
         */
        void drawHeader(EditorContext& ec);

        /**
         * @brief Draw one row of either list.
         *
         * @param hooks  The render hooks, which load the icon's picture.
         * @param entry  The example or the project.
         * @param invite What a click does, shown at the right while the pointer is on the row. Null for none.
         * @param menu   Draws the items of the row's menu. Empty for a row without one.
         * @return Whether the row was clicked and its project still exists.
         */
        static bool drawRow(
            EditorRenderHooks& hooks,
            const Entry& entry,
            const char* invite,
            const RowMenu& menu
        );

        /**
         * @brief Draw the notes at the right of a row: what is wrong with the entry, then when it was opened or what a click does.
         *
         * @param dl     The window's draw list.
         * @param entry  The example or the project.
         * @param invite What a click does. Null shows when the project was opened instead.
         * @param end    The x where the notes end, in screen pixels.
         * @param midY   The y of the row's middle, in screen pixels.
         * @return The x where the row's text must end.
         */
        static float drawRowNotes(
            ImDrawList* dl,
            const Entry& entry,
            const char* invite,
            float end,
            float midY
        );

        /**
         * @brief Draw a row's name, and under it what an example is or where a project is.
         *
         * Each is cut at @p end.
         *
         * @param dl    The window's draw list.
         * @param entry The example or the project.
         * @param textX The x where the text starts, in screen pixels.
         * @param end   The x where it must end.
         * @param midY  The y of the row's middle, in screen pixels.
         */
        static void drawRowText(ImDrawList* dl, const Entry& entry, float textX, float end, float midY);

        /**
         * @brief Draw the list of examples.
         *
         * A click on one asks for a new project made from a copy of it.
         *
         * @param ec Supplies the render hooks that load the icons, and takes the New Project request.
         */
        void drawExamples(EditorContext& ec);

        /**
         * @brief Draw the user's recent projects, with a search field above them.
         *
         * The list is as tall as the whole rows that fit in the panel.
         *
         * @param ec Supplies the render hooks. Its state takes the request to open a project, and the list that a project is removed from.
         * @return How much taller the list would be if it showed every row, in screen pixels.
         */
        float drawProjects(EditorContext& ec);

        /**
         * @brief Draw the rows of the projects that match the search.
         *
         * Projects whose folder is gone come last.
         *
         * @param ec As in drawProjects.
         */
        void drawProjectRows(EditorContext& ec);

    private:
        std::vector<Entry>       m_recent;
        std::vector<std::string> m_recentRoots;    ///< What m_recent was built from.
        double                   m_seenAt = -1.0;  ///< When the recent projects' folders were last looked at, as ImGui's time in seconds. Negative before the first time.

        std::filesystem::path m_examplesFolder;  ///< Holds the examples and their GALLERY file.
        std::vector<Entry>    m_examples;
        bool                  m_examplesScanned = false;

        float m_pageHeight = 0.0f;  ///< The page's height when it was last drawn, with every row of the list counted. 0 before the first draw.

        char m_filter[128] = {};
};

} // namespace Vkm::Engine

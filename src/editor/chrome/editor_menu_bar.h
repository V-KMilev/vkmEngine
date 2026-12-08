#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "ui/widgets/lists.h"

namespace Vkm::Engine {

class BuildController;
struct EditorContext;
struct EditorState;
struct Project;

/**
 * @brief The editor's top bar: the menus, the play controls, the names of the project and the scene, and the Build button.
 *
 * The dialogs that its items ask for are drawn elsewhere (`chrome/dialog/`), because a menu that closes also closes a popup opened inside it.
 */
class EditorMenuBar {
    public:
        EditorMenuBar() = default;
        ~EditorMenuBar() = default;

        EditorMenuBar(const EditorMenuBar& other) = delete;
        EditorMenuBar& operator=(const EditorMenuBar& other) = delete;

        EditorMenuBar(EditorMenuBar && other) = delete;
        EditorMenuBar& operator=(EditorMenuBar && other) = delete;

    public:
        void draw(EditorContext& ec, BuildController& build);

    private:
        /**
         * @brief Draw the Edit menu's items for the selection.
         *
         * @param ec The editor context that the commands check and run on.
         */
        void drawSelectionItems(EditorContext& ec);

        /**
         * @brief Draw the Entity menu's items that place entities.
         *
         * @param ec The editor context that the commands check and run on.
         */
        void drawPlacingItems(EditorContext& ec);

        void drawFileMenu(EditorContext& ec);

        /**
         * @brief Draw the projects of File > Open Recent.
         *
         * @param state Holds the recent projects, and takes the request to open the one clicked.
         */
        void drawRecentProjects(EditorState& state);

        void drawEditMenu(EditorContext& ec);

        /**
         * @brief Draw Edit > History: the undo and redo steps around the scene's present state.
         *
         * A click on one undoes or redoes up to it.
         *
         * @param ec Holds the history, and the scene that the steps change.
         */
        void drawHistory(EditorContext& ec);

        /// Draw the View menu.
        void drawViewMenu(EditorContext& ec);

        void drawWindowMenu(EditorContext& ec);

        void drawEntityMenu(EditorContext& ec);

        /**
         * @brief Draw the Help menu.
         *
         * @param ec The editor context that the commands check and run on.
         */
        void drawHelpMenu(EditorContext& ec);

        /**
         * @brief Draw the About window when the Help menu asked for it (Request::About).
         *
         * ImGui derives a popup's id from the window that opens it, so one opened inside the Help menu could not be drawn from outside.
         *
         * @param ec The frame's context.
         */
        void drawAboutPopup(EditorContext& ec);

        /**
         * @brief Draw the names of the project and of the scene, with a dot while something is unsaved.
         *
         * What has no room is left out, the project's name first.
         *
         * @param state  Holds the scene's file and history, and the project as it was saved.
         * @param edited The project as it is edited now.
         * @param left   The left end of the room for it, in the window's coordinates.
         * @param right  The right end, in the same coordinates.
         */
        static void drawTitle(const EditorState& state, const Project& edited, float left, float right);

        /**
         * @brief Draw the Build button at the right end of the bar.
         *
         * It starts a build, and shows how the last one went.
         *
         * @param ec    A click runs the build on it, or opens the Console's Build view.
         * @param build Supplies the state and the progress of the last run.
         * @return The x of the button's left edge, in the window's coordinates.
         */
        static float drawBuildChip(EditorContext& ec, BuildController& build);

    private:
        SectionedPicker m_create;  ///< The picker in Entity > Create.

        std::vector<std::string> m_recentRoots;  ///< The recent projects' folders, as they were when m_recentNames was filled.
        std::vector<std::string> m_recentNames;  ///< In the order of m_recentRoots.
};

} // namespace Vkm::Engine

#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "ui/bind_wait.h"
#include "ui/file_picker.h"
#include "io/project/project.h"

namespace Vkm::Platform {
class InputState;
} // namespace Vkm::Platform

namespace Vkm::Engine {

template <typename T>
class Rows;

struct EditorContext;

/**
 * @brief The Project Settings window. It edits what project.json says about the game.
 *
 * Edits go into FrameContext::project at once, and File > Save writes them with the scene. They are not undo steps.
 */
class ProjectSettingsPanel {
    public:
        ProjectSettingsPanel() = default;
        ~ProjectSettingsPanel() = default;

        ProjectSettingsPanel(const ProjectSettingsPanel& other) = delete;
        ProjectSettingsPanel& operator=(const ProjectSettingsPanel& other) = delete;

        ProjectSettingsPanel(ProjectSettingsPanel && other) = delete;
        ProjectSettingsPanel& operator=(ProjectSettingsPanel && other) = delete;

    public:
        /**
         * @brief Draw the window while Panels::showProjectSettings is set. Its close button clears that flag.
         *
         * @param ec Its FrameContext::project is edited.
         */
        void draw(EditorContext& ec);

        /// Whether an action's "+" waits for a key or a button. The editor's shortcuts give way while it does.
        bool isListening() const { return m_wait.waiting(); }

    private:
        /// The pages, in their order at the side of the window.
        enum class Page {
            Project,
            Multiplayer,
            Input,
            Fonts,
            StartupLogos,
            Count
        };

    private:
        /// Apply the edits to the session, once no edit is in progress.
        void applyEdits(EditorContext& ec);

        /// Draw the page about the project itself.
        void drawProject(EditorContext& ec, Project& project);

        /// Draw the row of the game's icon, with a note when there is none or when it cannot be used.
        void drawIcon(EditorContext& ec, Rows<Project>& rows);

        /// Draw the list of the logos that are shown after the engine's.
        void drawSplash(Project& project);

        /// Draw the list of the project's own font files.
        void drawFonts(Project& project);

        /**
         * @brief Draw the game's input actions, and bind the next key or mouse button pressed to the action that waits for one.
         *
         * @param project Its actions are edited.
         * @param device  The state of the keys and mouse buttons.
         */
        void drawActions(Project& project, const Platform::InputState& device);

        /**
         * @brief Draw the row of one action. A click on a binding removes it, and "+" waits for another key.
         *
         * @param action The action to edit.
         * @param index  Its index in the list.
         * @param device The state of the keys and mouse buttons.
         * @return Whether its remove button was pressed. The caller removes the action.
         */
        bool drawAction(InputAction& action, size_t index, const Platform::InputState& device);

        /// Draw the field for the name of a new action and its Add button. The list stays sorted by name.
        void drawNewAction(std::vector<InputAction>& actions);

    private:
        Page m_page = Page::Project;

        FilePicker m_scenePicker;
        FilePicker m_imagePicker;  ///< For the icon and for every logo.
        FilePicker m_fontPicker;   ///< For every font.
        FilePicker m_newLogo;
        FilePicker m_newFont;

        std::string m_iconRead;          ///< The icon that m_iconFits is about.
        bool        m_iconFits = false;  ///< Whether that icon can be read (decodeIcon).

        BindWait<size_t> m_wait;  ///< The index of the action whose "+" waits for a key or button.

        std::vector<bool> m_wasDown;  ///< For every key and then every mouse button, whether it was down when last looked at.

        std::string m_newAction;

        bool m_clockEdited = false;  ///< Whether the tick rate or the actions changed since they were last applied.
        bool m_fontsEdited = false;  ///< Whether the fonts changed since they were last applied.
};

} // namespace Vkm::Engine

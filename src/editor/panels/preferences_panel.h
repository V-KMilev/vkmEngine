#pragma once

#include "preferences_page.h"
#include "ui/bind_wait.h"

namespace Vkm::Engine {

struct EditorState;
struct EditorContext;
struct EditorKeybinds;
struct KeyBind;
struct Preferences;

/**
 * @brief The Preferences window.
 *
 * It holds the settings that belong to the user and not to a scene or project.
 */
class PreferencesPanel {
    public:
        PreferencesPanel() = default;
        ~PreferencesPanel() = default;

        PreferencesPanel(const PreferencesPanel& other) = delete;
        PreferencesPanel& operator=(const PreferencesPanel& other) = delete;

        PreferencesPanel(PreferencesPanel && other) = delete;
        PreferencesPanel& operator=(PreferencesPanel && other) = delete;

    public:
        /**
         * @brief Draw the window while Panels::showPreferences is set.
         *
         * Its close button clears that flag.
         *
         * @param ec Its Preferences are edited.
         */
        void draw(EditorContext& ec);

        /// Show @p page from the next draw on.
        void show(PreferencesPage page) { m_page = page; }

        /**
         * @brief Whether a row of the key bindings waits for a key.
         *
         * No shortcut may act while it does.
         *
         * @return True from a click on the row's button until a key is pressed, a click cancels, or the page is left.
         */
        bool isCapturingKey() const { return m_wait.waiting(); }

    private:
        void drawCameraPage(EditorState& state);
        void drawGizmoPage(EditorState& state);
        void drawDisplayPage(EditorState& state);
        void drawAgentsPage(EditorState& state);

        /// Draw the key bindings by group.
        void drawKeybinds(EditorState& state);

        /**
         * @brief Draw the row of one key binding, with a mark when another action has the same key.
         *
         * A click on its button makes the row wait for a key.
         *
         * @param keybinds All key bindings, to find others with the same key.
         * @param label    A label from KEYBINDS. Its address identifies the row that waits for a key.
         * @param bind     A key pressed while the row waits is written to it.
         */
        void drawKeybindRow(const EditorKeybinds& keybinds, const char* label, KeyBind& bind);

        /// Draw the dialog that asks whether to reset the page shown, because undo does not reach the preferences.
        void drawReset(Preferences& prefs);

    private:
        PreferencesPage m_page = PreferencesPage::Camera;

        bool m_confirmReset = false;  ///< Whether drawReset's dialog is open.

        double m_copiedUntil = 0.0;  ///< When Copy stops saying "Copied", on ImGui's clock.

        BindWait<const char*> m_wait;  ///< The label of the row that waits for a key.
};

} // namespace Vkm::Engine

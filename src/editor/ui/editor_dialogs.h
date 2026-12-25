#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

#include <imgui.h>

#include "ui/style/editor_icons.h"

namespace Vkm::Engine {

enum class DialogResult {
    None,     ///< The dialog stays open.
    Confirm,  ///< The confirm button or Enter.
    Alt,      ///< The third button, such as "Don't Save".
    Cancel,   ///< The Cancel button or Escape.
};

/// A picker is wider than a form, and as tall as the user drags it.
enum class DialogKind { Form, Picker };

/**
 * @brief Begin a centered modal dialog while @p wantOpen is true, and close it on the frame it turns false.
 *
 * While another dialog is open, this one waits.
 *
 * @param title    The dialog's title, which is also its popup id.
 * @param wantOpen Whether the dialog should be open. Cleared here when ImGui closed it by itself.
 * @param kind     A form or a picker.
 * @return Whether the dialog is open. Only then draw the content, and call dialogButtons and endDialog.
 */
bool beginDialog(const char* title, bool& wantOpen, DialogKind kind = DialogKind::Form);

/**
 * @brief Begin a window with the editor's title bar, as ImGui::Begin does.
 *
 * The caller ends it whatever this returns.
 *
 * @param name  The title, which is also the window's id.
 * @param open  Cleared by the window's close button. Null draws no close button.
 * @param flags ImGui's window flags.
 * @return Whether the window is showing.
 */
bool beginTitledWindow(const char* name, bool* open, ImGuiWindowFlags flags);

/// One page of a settings window.
struct SettingsPage {
    const char* name = "";
    EditorIcon  icon = EditorIcon::None;
};

/**
 * @brief The row under a settings window's page.
 *
 * Each part is drawn only when given.
 */
struct SettingsFooter {
    const char* words  = nullptr;  ///< In the hint color, at the left.
    const char* button = nullptr;  ///< The label of the button at the right.
};

/**
 * @brief Begin a settings window: the list of its pages at the left, the page shown at the right.
 *
 * @param title The title, which is also the window's id.
 * @param show  Cleared by the window's close button.
 * @param pages In the order the list shows them.
 * @param count The number of pages.
 * @param page  The page shown, an index into @p pages. A click in the list changes it.
 * @return True when the window is drawn and endSettingsWindow must follow. False when it is already ended.
 */
bool beginSettingsWindow(
    const char* title,
    bool& show,
    const SettingsPage* pages,
    size_t count,
    size_t& page
);

/**
 * @brief End a settings window that beginSettingsWindow returned true for, and draw its footer.
 *
 * @param footer The text and the button under the page.
 * @return Whether the footer's button was pressed.
 */
bool endSettingsWindow(const SettingsFooter& footer);

/// The buttons that end a dialog.
struct DialogChoice {
    const char* confirmLabel;              ///< The rightmost button, and the default.
    const char* altLabel       = nullptr;  ///< Left of Cancel. Null for no third button.
    bool        confirmEnabled = true;     ///< For the button and for Enter.
    bool        fieldCommitted = false;    ///< Whether a text field returned true from EnterReturnsTrue this frame.
    bool        destructive    = false;    ///< Draws the confirm button in the danger color.
};

/**
 * @brief Draw the dialog's buttons at the right: [alt] [Cancel] [Confirm].
 *
 * Any answer closes the dialog.
 *
 * Escape cancels. Enter confirms, except while a text field has the keyboard (DialogChoice::fieldCommitted).
 *
 * @param wantOpen The flag that was given to beginDialog. Any answer clears it.
 * @param choice   The labels, and how the confirm button behaves.
 * @return The answer, or None while the dialog stays open.
 */
DialogResult dialogButtons(bool& wantOpen, const DialogChoice& choice);

/// End the dialog when beginDialog returned true.
void endDialog();

/// Draw the name of a dialog's field above it.
void dialogLabel(const char* text);

/**
 * @brief Give @p path relative to the project when it lies inside, else absolute, and cut in its middle when it is too long.
 *
 * The project's folder itself is given by its name.
 *
 * @param path  Absolute, or from the project's root.
 * @param width The room for the text, in screen pixels.
 * @return The text to draw.
 */
std::string shownPath(const std::filesystem::path& path, float width);

/// Draw @p path as shownPath gives it, with the whole path as a tooltip when it differs.
void pathLine(const std::filesystem::path& path);

/**
 * @brief Draw the rename dialog.
 *
 * The caller does the renaming.
 *
 * @param title   Also the popup's id.
 * @param open    Set by the caller to open the dialog. Any answer clears it.
 * @param buf     The caller writes the current name into it before opening.
 * @param bufSize The size of @p buf.
 * @return True on the frame the user confirms a name that is not empty.
 */
bool renameDialog(const char* title, bool& open, char* buf, size_t bufSize);

} // namespace Vkm::Engine

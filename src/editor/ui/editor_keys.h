#pragma once

#include <cstddef>

#include <imgui.h>

#include "input/editor_keybinds.h"

namespace Vkm::Engine {

inline constexpr ImGuiKey RENAME_KEY = ImGuiKey_F2;  ///< Renames the Hierarchy's active row, or the asset whose tile is under the pointer. Not configurable.

/**
 * @brief The ImGui key that stands for one of the engine's keys.
 *
 * @param key A key of the engine's list.
 * @return The ImGui key, or ImGuiKey_None for a key ImGui does not have (F25).
 */
ImGuiKey imguiKey(Platform::Key key);

/**
 * @brief Whether @p bind was pressed this frame with exactly its modifiers: Ctrl+Shift+Z is not Ctrl+Z.
 *
 * @param bind   The keybind.
 * @param repeat Whether a held key counts again at the key-repeat rate.
 * @return True on the frame of the press, and on each repeat when @p repeat is set.
 */
bool isPressed(const KeyBind& bind, bool repeat = true);

/**
 * @brief Write a keybind's label, such as "Ctrl+D".
 *
 * @param bind    The keybind.
 * @param buf     Receives the label, cut to fit.
 * @param bufSize The size of @p buf.
 * @return @p buf.
 */
const char* getKeyBindLabel(const KeyBind& bind, char* buf, size_t bufSize);

/**
 * @brief A keybind's label by value, so it can be written inline as a MenuItem's shortcut.
 */
struct KeyLabel {
    char buf[48];
    operator const char*() const { return buf; }
};
inline KeyLabel keyLabel(const KeyBind& bind) {
    KeyLabel out;
    getKeyBindLabel(bind, out.buf, sizeof(out.buf));
    return out;
}

} // namespace Vkm::Engine

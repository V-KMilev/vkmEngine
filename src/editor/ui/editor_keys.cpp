#include "ui/editor_keys.h"

#include <cstdio>
#include <cstring>
#include <iterator>

namespace Vkm::Engine {

namespace {

constexpr ImGuiKey IMGUI_KEYS[] = {
    ImGuiKey_Space, ImGuiKey_Apostrophe, ImGuiKey_Comma, ImGuiKey_Minus, ImGuiKey_Period, ImGuiKey_Slash,
    ImGuiKey_0, ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4, ImGuiKey_5, ImGuiKey_6, ImGuiKey_7, ImGuiKey_8, ImGuiKey_9,
    ImGuiKey_Semicolon, ImGuiKey_Equal,
    ImGuiKey_A, ImGuiKey_B, ImGuiKey_C, ImGuiKey_D, ImGuiKey_E, ImGuiKey_F, ImGuiKey_G, ImGuiKey_H, ImGuiKey_I,
    ImGuiKey_J, ImGuiKey_K, ImGuiKey_L, ImGuiKey_M, ImGuiKey_N, ImGuiKey_O, ImGuiKey_P, ImGuiKey_Q, ImGuiKey_R,
    ImGuiKey_S, ImGuiKey_T, ImGuiKey_U, ImGuiKey_V, ImGuiKey_W, ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z,
    ImGuiKey_LeftBracket, ImGuiKey_Backslash, ImGuiKey_RightBracket, ImGuiKey_GraveAccent,
    ImGuiKey_Oem102, ImGuiKey_Oem102,
    ImGuiKey_Escape, ImGuiKey_Enter, ImGuiKey_Tab, ImGuiKey_Backspace, ImGuiKey_Insert, ImGuiKey_Delete,
    ImGuiKey_RightArrow, ImGuiKey_LeftArrow, ImGuiKey_DownArrow, ImGuiKey_UpArrow,
    ImGuiKey_PageUp, ImGuiKey_PageDown, ImGuiKey_Home, ImGuiKey_End,
    ImGuiKey_CapsLock, ImGuiKey_ScrollLock, ImGuiKey_NumLock, ImGuiKey_PrintScreen, ImGuiKey_Pause,
    ImGuiKey_F1, ImGuiKey_F2, ImGuiKey_F3, ImGuiKey_F4, ImGuiKey_F5, ImGuiKey_F6, ImGuiKey_F7, ImGuiKey_F8,
    ImGuiKey_F9, ImGuiKey_F10, ImGuiKey_F11, ImGuiKey_F12, ImGuiKey_F13, ImGuiKey_F14, ImGuiKey_F15, ImGuiKey_F16,
    ImGuiKey_F17, ImGuiKey_F18, ImGuiKey_F19, ImGuiKey_F20, ImGuiKey_F21, ImGuiKey_F22, ImGuiKey_F23, ImGuiKey_F24,
    ImGuiKey_None,
    ImGuiKey_Keypad0, ImGuiKey_Keypad1, ImGuiKey_Keypad2, ImGuiKey_Keypad3, ImGuiKey_Keypad4,
    ImGuiKey_Keypad5, ImGuiKey_Keypad6, ImGuiKey_Keypad7, ImGuiKey_Keypad8, ImGuiKey_Keypad9,
    ImGuiKey_KeypadDecimal, ImGuiKey_KeypadDivide, ImGuiKey_KeypadMultiply, ImGuiKey_KeypadSubtract,
    ImGuiKey_KeypadAdd, ImGuiKey_KeypadEnter, ImGuiKey_KeypadEqual,
    ImGuiKey_LeftShift, ImGuiKey_LeftCtrl, ImGuiKey_LeftAlt, ImGuiKey_LeftSuper,
    ImGuiKey_RightShift, ImGuiKey_RightCtrl, ImGuiKey_RightAlt, ImGuiKey_RightSuper, ImGuiKey_Menu,
};  ///< In Platform::Key's order. The two World keys have the same ImGui key.
static_assert(
    std::size(IMGUI_KEYS) == static_cast<size_t>(Platform::Key::Count),
    "a row for every key of the engine's list"
);

const char* keyFaceName(ImGuiKey key) {
    switch (key) {
        case ImGuiKey_Escape:       return "Esc";
        case ImGuiKey_LeftBracket:  return "[";
        case ImGuiKey_RightBracket: return "]";
        case ImGuiKey_Comma:        return ",";
        case ImGuiKey_Period:       return ".";
        case ImGuiKey_Slash:        return "/";
        case ImGuiKey_Backslash:    return "\\";
        case ImGuiKey_Semicolon:    return ";";
        case ImGuiKey_Apostrophe:   return "'";
        case ImGuiKey_Minus:        return "-";
        case ImGuiKey_Equal:        return "=";
        case ImGuiKey_GraveAccent:  return "`";
        default:                    return ImGui::GetKeyName(key);
    }
}

} // namespace

ImGuiKey imguiKey(Platform::Key key) {
    const auto index = static_cast<size_t>(key);
    return index < std::size(IMGUI_KEYS) ? IMGUI_KEYS[index] : ImGuiKey_None;
}

bool isPressed(const KeyBind& bind, bool repeat) {
    const ImGuiKey key = imguiKey(bind.key);
    if (key == ImGuiKey_None || !ImGui::IsKeyPressed(key, repeat)) return false;

    const ImGuiIO& io = ImGui::GetIO();
    if (((bind.mods & KEY_MOD_CTRL)  != 0) != io.KeyCtrl)  return false;
    if (((bind.mods & KEY_MOD_SHIFT) != 0) != io.KeyShift) return false;
    if (((bind.mods & KEY_MOD_ALT)   != 0) != io.KeyAlt)   return false;

    return true;
}

const char* getKeyBindLabel(const KeyBind& bind, char* buf, size_t bufSize) {
    char prefix[32] = {};
    if (bind.mods & KEY_MOD_CTRL)  std::strcat(prefix, "Ctrl+");
    if (bind.mods & KEY_MOD_SHIFT) std::strcat(prefix, "Shift+");
    if (bind.mods & KEY_MOD_ALT)   std::strcat(prefix, "Alt+");

    const char* keyName = keyFaceName(imguiKey(bind.key));
    snprintf(buf, bufSize, "%s%s", prefix, keyName);
    return buf;
}

} // namespace Vkm::Engine

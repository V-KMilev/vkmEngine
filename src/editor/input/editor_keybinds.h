#pragma once

#include <cstdint>

#include "vkm_platform/input/key.h"

namespace Vkm::Engine {

// The modifier bits of KeyBind::mods.
inline constexpr uint8_t KEY_MOD_NONE  = 0;
inline constexpr uint8_t KEY_MOD_CTRL  = 1 << 0;
inline constexpr uint8_t KEY_MOD_SHIFT = 1 << 1;
inline constexpr uint8_t KEY_MOD_ALT   = 1 << 2;

/// One key, with its KEY_MOD_ bits.
struct KeyBind {
    Platform::Key key{};
    uint8_t       mods = KEY_MOD_NONE;

    bool operator==(const KeyBind& o) const { return key == o.key && mods == o.mods; }
    bool operator!=(const KeyBind& o) const { return !(*this == o); }
};

/**
 * @brief Every keybind that a person can change, as (field, group, label, key, mods), in the order that Preferences shows them.
 *
 * The name of the field is the key in the saved file, so renaming a field loses what people had set for it. Keep the rows of a group together.
 */
#define VKM_EDITOR_KEYBINDS(ROW) \
    ROW(newScene,             "File",                            "New Scene",        Platform::Key::N,            KEY_MOD_CTRL) \
    ROW(save,                 "File",                            "Save",             Platform::Key::S,            KEY_MOD_CTRL) \
    ROW(saveAs,               "File",                            "Save As",          Platform::Key::S,            KEY_MOD_CTRL | KEY_MOD_SHIFT) \
    ROW(loadScene,            "File",                            "Open Scene",       Platform::Key::O,            KEY_MOD_CTRL) \
    ROW(build,                "File",                            "Build",            Platform::Key::B,            KEY_MOD_CTRL) \
    ROW(undo,                 "Edit",                            "Undo",             Platform::Key::Z,            KEY_MOD_CTRL) \
    ROW(redo,                 "Edit",                            "Redo",             Platform::Key::Z,            KEY_MOD_CTRL | KEY_MOD_SHIFT) \
    ROW(playStop,             "Play (live during a session)",    "Play / Stop",      Platform::Key::P,            KEY_MOD_CTRL) \
    ROW(pauseResume,          "Play (live during a session)",    "Pause / Resume",   Platform::Key::P,            KEY_MOD_CTRL | KEY_MOD_SHIFT) \
    ROW(ejectView,            "Play (live during a session)",    "Eject / Return",   Platform::Key::F8,           KEY_MOD_NONE) \
    ROW(toggleEditor,         "Play (live during a session)",    "Toggle Editor",    Platform::Key::F5,           KEY_MOD_NONE) \
    ROW(toggleHierarchy,      "Windows & Panels",                "Toggle Hierarchy", Platform::Key::Digit1,       KEY_MOD_CTRL) \
    ROW(toggleInspector,      "Windows & Panels",                "Toggle Inspector", Platform::Key::Digit2,       KEY_MOD_CTRL) \
    ROW(toggleAssets,         "Windows & Panels",                "Toggle Assets",    Platform::Key::Digit3,       KEY_MOD_CTRL) \
    ROW(toggleRenderSettings, "Windows & Panels",                "Render Settings",  Platform::Key::Digit4,       KEY_MOD_CTRL) \
    ROW(toggleTerrain,        "Windows & Panels",                "Toggle Terrain",   Platform::Key::Digit5,       KEY_MOD_CTRL) \
    ROW(showConsole,          "Windows & Panels",                "Console",          Platform::Key::Digit6,       KEY_MOD_CTRL) \
    ROW(toggleChat,           "Windows & Panels",                "Toggle AI Chat",   Platform::Key::Digit7,       KEY_MOD_CTRL) \
    ROW(openPreferences,      "Windows & Panels",                "Preferences",      Platform::Key::Comma,        KEY_MOD_CTRL) \
    ROW(deleteEntity,         "Entity",                          "Delete",           Platform::Key::Delete,       KEY_MOD_NONE) \
    ROW(deselect,             "Entity",                          "Deselect",         Platform::Key::Escape,       KEY_MOD_NONE) \
    ROW(duplicate,            "Entity",                          "Duplicate",        Platform::Key::D,            KEY_MOD_CTRL) \
    ROW(copyEntity,           "Entity",                          "Copy",             Platform::Key::C,            KEY_MOD_CTRL) \
    ROW(cutEntity,            "Entity",                          "Cut",              Platform::Key::X,            KEY_MOD_CTRL) \
    ROW(pasteEntity,          "Entity",                          "Paste",            Platform::Key::V,            KEY_MOD_CTRL) \
    ROW(selectAll,            "Entity",                          "Select All",       Platform::Key::A,            KEY_MOD_CTRL) \
    ROW(alignWithView,        "Entity",                          "Align With View",  Platform::Key::F,            KEY_MOD_CTRL | KEY_MOD_SHIFT) \
    ROW(dropToGround,         "Entity",                          "Drop to Ground",   Platform::Key::End,          KEY_MOD_NONE) \
    ROW(groupSelection,       "Entity",                          "Group",            Platform::Key::G,            KEY_MOD_CTRL) \
    ROW(hideSelection,        "Entity",                          "Hide in View",     Platform::Key::H,            KEY_MOD_NONE) \
    ROW(showAll,              "Entity",                          "Show All in View", Platform::Key::H,            KEY_MOD_ALT) \
    ROW(frame,                "View",                            "Frame",            Platform::Key::F,            KEY_MOD_NONE) \
    ROW(toggleOrthographic,   "View",                            "Orthographic",     Platform::Key::Keypad5,      KEY_MOD_NONE) \
    ROW(toggleGrid,           "View",                            "Grid",             Platform::Key::G,            KEY_MOD_NONE) \
    ROW(gizmoSelect,          "Gizmo (disabled during fly-cam)", "Select",           Platform::Key::Q,            KEY_MOD_NONE) \
    ROW(gizmoTranslate,       "Gizmo (disabled during fly-cam)", "Move",             Platform::Key::W,            KEY_MOD_NONE) \
    ROW(gizmoRotate,          "Gizmo (disabled during fly-cam)", "Rotate",           Platform::Key::E,            KEY_MOD_NONE) \
    ROW(gizmoScale,           "Gizmo (disabled during fly-cam)", "Scale",            Platform::Key::R,            KEY_MOD_NONE) \
    ROW(gizmoToggleSpace,     "Gizmo (disabled during fly-cam)", "Local/World",      Platform::Key::X,            KEY_MOD_NONE) \
    ROW(terrainBrushSmaller,  "Terrain Brush",                   "Smaller Brush",    Platform::Key::LeftBracket,  KEY_MOD_NONE) \
    ROW(terrainBrushLarger,   "Terrain Brush",                   "Larger Brush",     Platform::Key::RightBracket, KEY_MOD_NONE)

/// Every keybind that a person can change, with its default.
struct EditorKeybinds {
#define VKM_KEYBIND_FIELD(field, group, label, key, mods) KeyBind field = { key, mods };
    VKM_EDITOR_KEYBINDS(VKM_KEYBIND_FIELD)
#undef VKM_KEYBIND_FIELD
};

/// How one keybind is shown in Preferences and how it is saved.
struct KeybindEntry {
    const char*               group;     ///< The heading that Preferences shows it under.
    const char*               label;
    const char*               jsonName;  ///< Its key in the saved file.
    KeyBind EditorKeybinds::* field;
};

inline constexpr KeybindEntry KEYBINDS[] = {
#define VKM_KEYBIND_ROW(field, group, label, key, mods) { group, label, #field, &EditorKeybinds::field },
    VKM_EDITOR_KEYBINDS(VKM_KEYBIND_ROW)
#undef VKM_KEYBIND_ROW
};  ///< In the order that Preferences shows them.

/**
 * @brief Asks whether a keybind was pressed this frame with exactly its modifiers.
 *
 * @param bind   The keybind.
 * @param repeat Whether a held key counts again at the key-repeat rate. False for a toggle.
 */
using KeyPressed = bool (*)(const KeyBind& bind, bool repeat);

} // namespace Vkm::Engine

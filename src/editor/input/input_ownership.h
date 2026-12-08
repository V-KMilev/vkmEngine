#pragma once

#include <cstdint>
#include <optional>

#include "vkm_platform/window/window.h"

namespace Vkm::Engine {

/**
 * @brief What a click would go to, in the order that a press is offered.
 *
 * Captured comes before all the others.
 */
enum class PointerOwner : uint8_t {
    Panel,        ///< Anything outside the viewport.
    Overlay,      ///< The tool strip, the view bar or the navigation axes.
    GizmoHandle,  ///< Also a drag of it, wherever the pointer has gone since.
    GameUI,       ///< An element of the game's UI that blocks clicks.
    Scene,
    Captured      ///< Nothing: the cursor is hidden and grabbed.
};

/**
 * @brief What the ownership is decided from.
 *
 * The hovers are over what the last frame drew.
 */
struct InputSignals {
    bool viewportHovered = false;  ///< With no other ImGui window above it.
    bool overlayHovered  = false;  ///< The pointer is over what PointerOwner::Overlay lists.
    bool gizmoHovered    = false;
    bool gizmoDragging   = false;  ///< Wherever the pointer has gone.
    bool stroking        = false;  ///< A terrain stroke is held, wherever the pointer has gone.
    bool gameUIHovered   = false;  ///< Over an element that blocks clicks.
    bool cursorCaptured  = false;
    bool playing         = false;
    bool ejected         = false;  ///< The viewport shows the editor's view during a session.
    bool typing          = false;  ///< A text field has the keyboard.
    bool popupOpen       = false;  ///< A menu, a popup or a dialog has the keys.
    bool rebinding       = false;  ///< Preferences or Project Settings waits for a key to bind.
    bool consoleKeys     = false;  ///< The Console's list had the keyboard and a selected line.
    bool previewHovered  = false;
};

/**
 * @brief Who has the pointer and the keyboard this frame.
 *
 * During a session, the keys and buttons over the viewport go to the game, except the keys of the play controls and the one that hides the editor.
 */
struct InputOwnership {
    PointerOwner pointer    = PointerOwner::Panel;
    bool         playing    = false;
    bool         ejected    = false;
    bool         typing     = false;
    bool         popupOpen  = false;
    bool         rebinding  = false;
    bool         midGesture = false;  ///< A gizmo drag or a terrain stroke is under way.
    bool         console    = false;  ///< The Console's list has the keys that it answers itself.
    bool         preview    = false;  ///< The pointer is over a preview, which has the keys that frame a view.

    /**
     * @brief Whether Copy and Cut act on the selected entities.
     *
     * @return False while the Console's list has the keys.
     */
    bool copiesEntities() const { return !console; }

    /**
     * @brief Whether the keys that frame a view act on the scene's view.
     *
     * @return False while the pointer is over a preview.
     */
    bool framesScene() const { return !preview; }

    /**
     * @brief Whether the viewport shows the game.
     *
     * @return True in a session that is not ejected.
     */
    bool gameHasViewport() const { return playing && !ejected; }

    /**
     * @brief Whether a running game has the keyboard.
     *
     * @return True while the game has the viewport and the pointer is on it.
     */
    bool gameHasKeyboard() const { return gameHasViewport() && pointer != PointerOwner::Panel; }

    /**
     * @brief Whether the keys belong to the editor's own UI, before any keybind.
     *
     * @return True while a press must not run a keybind of the editor.
     */
    bool uiHasKeys() const { return typing || popupOpen || rebinding; }

    /**
     * @brief Whether the editor's shortcuts may act on this frame's keys.
     *
     * @return True when neither the game nor the editor's own UI has the keyboard, and no drag or stroke is held.
     */
    bool editorHasKeys() const { return !gameHasKeyboard() && !uiHasKeys() && !midGesture; }

    /**
     * @brief Whether the keys of the play controls and of hiding the editor may act.
     *
     * @return True unless the editor's own UI has the keyboard, or a drag or a stroke is held.
     */
    bool editorHasSessionKeys() const { return !uiHasKeys() && !midGesture; }

    /**
     * @brief Whether the pointer belongs to the editor's own UI.
     *
     * @return True over a panel, an overlay or a gizmo handle.
     */
    bool panelsOwnPointer() const {
        return pointer == PointerOwner::Panel || pointer == PointerOwner::Overlay
            || pointer == PointerOwner::GizmoHandle;
    }

    /**
     * @brief Whether the keyboard belongs to the editor's own UI.
     *
     * @return True while the editor's UI has the keys, or while the game has the viewport and the pointer is not on it.
     */
    bool panelsOwnKeyboard() const { return uiHasKeys() || (gameHasViewport() && !gameHasKeyboard()); }

    /**
     * @brief Whether the game is told that the pointer is not its own.
     *
     * In the editor's view the game's UI would otherwise scroll under the author's cursor, and change a saved offset with no undo step.
     *
     * @return panelsOwnPointer() while the game has the viewport, otherwise true.
     */
    bool hostOwnsPointer() const { return !gameHasViewport() || panelsOwnPointer(); }

    /**
     * @brief Whether the game is told that the keyboard is not its own.
     *
     * @return panelsOwnKeyboard(), or true while the view is ejected.
     */
    bool hostOwnsKeyboard() const { return ejected || panelsOwnKeyboard(); }

    /**
     * @brief Whether a handle of the transform gizmo may light up under the pointer and start a drag.
     *
     * @return True over a handle, the game's UI or the scene.
     */
    bool gizmoMayHover() const {
        return pointer == PointerOwner::GizmoHandle || pointer == PointerOwner::GameUI
            || pointer == PointerOwner::Scene;
    }

    /**
     * @brief Whether the navigation axes may light up under the pointer.
     *
     * @return True on the viewport while the cursor is not captured.
     */
    bool navigationMayHover() const {
        return pointer != PointerOwner::Panel && pointer != PointerOwner::Captured;
    }

    /**
     * @brief Whether a left click in the viewport selects what is under it.
     *
     * @return True over the scene or the game's UI, while the game does not have the viewport.
     */
    bool clickPicks() const {
        return !gameHasViewport() && (pointer == PointerOwner::Scene || pointer == PointerOwner::GameUI);
    }
};

/**
 * @brief Decide who has the pointer and the keyboard this frame.
 *
 * @param signals What the editor and the window report.
 * @return The frame's ownership.
 */
inline InputOwnership resolveInputOwnership(const InputSignals& signals) {
    InputOwnership owner;
    owner.playing    = signals.playing;
    owner.ejected    = signals.playing && signals.ejected;
    owner.typing     = signals.typing;
    owner.popupOpen  = signals.popupOpen;
    owner.rebinding  = signals.rebinding;
    owner.midGesture = signals.gizmoDragging || signals.stroking;
    owner.console    = signals.consoleKeys;
    owner.preview    = signals.previewHovered;

    if (signals.cursorCaptured)        owner.pointer = PointerOwner::Captured;
    else if (signals.gizmoDragging)    owner.pointer = PointerOwner::GizmoHandle;
    else if (!signals.viewportHovered) owner.pointer = PointerOwner::Panel;
    else if (signals.overlayHovered)   owner.pointer = PointerOwner::Overlay;
    else if (signals.gizmoHovered)     owner.pointer = PointerOwner::GizmoHandle;
    else if (signals.gameUIHovered)    owner.pointer = PointerOwner::GameUI;
    else                               owner.pointer = PointerOwner::Scene;
    return owner;
}

/**
 * @brief The viewport hover to give the next frame's signals.
 *
 * While the cursor is captured, ImGui's hover means nothing. The cursor comes back where it was captured, so the hover from before is still right.
 *
 * @param previous The hover of this frame's signals.
 * @param seen     ImGui's viewport hover this frame.
 * @param owner    This frame's ownership.
 * @return @p seen, or @p previous while the cursor is captured.
 */
inline bool nextViewportHover(bool previous, bool seen, const InputOwnership& owner) {
    return owner.pointer == PointerOwner::Captured ? previous : seen;
}

/**
 * @brief The cursor mode that the editor asks for (CursorAsks::host).
 *
 * @param navigating    See CameraControllerSystem::isNavigating().
 * @param gameHasCursor See PlaySession::gameHasCursor().
 * @return Disabled while the camera flies. Nothing while the game has the cursor, so that its own mode is used. Else Normal.
 */
inline std::optional<Platform::CursorMode> editorCursorMode(bool navigating, bool gameHasCursor) {
    if (navigating) return Platform::CursorMode::Disabled;
    if (gameHasCursor) return std::nullopt;
    return Platform::CursorMode::Normal;
}

} // namespace Vkm::Engine

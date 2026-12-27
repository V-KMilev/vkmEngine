#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "core/render_mode.h"
#include "ecs/entity.h"

namespace Vkm::Platform {
class InputState;
class Window;
} // namespace Vkm::Platform

namespace Vkm::Engine {

class Clock;

/**
 * @brief What an authoring host tells the engine about the frame it draws over.
 *
 * Unset, it is the whole window with nothing captured.
 *
 * Written in the Editor stage, so earlier stages see the previous frame's.
 */
struct HostChrome {
    /**
     * @brief A rect in framebuffer pixels, origin at the top left.
     */
    struct ViewportRect {
        uint32_t x      = 0;
        uint32_t y      = 0;
        uint32_t width  = 0;
        uint32_t height = 0;
    };

    /**
     * @brief What of the world's effects an authoring host plays while the world stands still.
     *
     * The weather moves with them.
     */
    struct EffectPreview {
        bool                  playing  = true;
        bool                  paused   = false;  ///< Held where they are, still drawn.
        bool                  all      = true;   ///< Every emitter, not only those under `roots`.
        std::vector<EntityId> roots;             ///< Whose subtrees play, and the only ones whose bursts fire, over and over.
        uint64_t              restarts = 0;      ///< A change starts them over.
    };

    /**
     * @brief What a host has the frame display: a debug view in place of the picture, and the world grid.
     */
    struct Display {
        RenderMode mode{};  ///< RenderMode::Lit is the picture.

        // The world grid: an axis's line, and the plane of each two axes on.
        bool gridAxisX = false;
        bool gridAxisY = false;
        bool gridAxisZ = false;

        /**
         * @brief Whether the grid draws at all.
         *
         * @return True when any of its axes is on.
         */
        bool gridShown() const { return gridAxisX || gridAxisY || gridAxisZ; }
    };

    ViewportRect          viewport;                   ///< Where the scene renders, in framebuffer pixels (Window::framebufferScale); a zero extent is the whole window.
    bool                  capturePointer  = false;    ///< The host's UI has the pointer: under the cursor, dragging, or the view taken from the game.
    bool                  captureKeyboard = false;    ///< The host's UI has the keyboard, even with the pointer outside: a field typed into, a key awaited, or the view taken from the game.
    bool                  authoring       = false;    ///< The host may change the world this frame, so nothing is kept for a fixed Mesh (Mesh::movable).
    bool                  viewTaken       = false;    ///< The host has taken the view from a running game, so the game's canvases are not laid out over it.
    EffectPreview         effectPreview;              ///< What plays while authoring with the world still; it changes nothing of the scene.
    std::vector<EntityId> hiddenInView;               ///< Roots whose subtrees are hidden whole while `authoring`, as a Hidden one is (HiddenSet). A game hides with setHidden.
    std::vector<EntityId> faintScreens;               ///< Canvases that are drawn faint and under the others, and that a click goes through (UIDrawData::faintTarget): the screens that nobody works on.
    bool                  answersClose    = false;    ///< The host answers the window's close button itself; otherwise the button ends the session.
    Display               display;
    Platform::InputState* hands           = nullptr;  ///< What the game reads in place of the window's keys, buttons and pointer, as while an AI agent plays it, or null. The host's, which the engine reads once a frame and then ends the frame of. The window's cursor stays free.

    /**
     * @brief The viewport, a zero extent filled from @p window.
     *
     * @param window Null gives a zero rect.
     * @return In framebuffer pixels; zero-sized only if the window is.
     */
    ViewportRect viewportIn(const Platform::Window* window) const;

    /**
     * @brief How long this frame's preview of the world's effects lasts (EffectPreview).
     *
     * @param clock The engine's, which says whether the world stands still.
     * @return Seconds, zero while the preview is paused. None unless an authoring host plays one over a world that stands still.
     */
    std::optional<float> previewSeconds(const Clock& clock) const;
};

} // namespace Vkm::Engine

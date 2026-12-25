#pragma once

#include "core/system.h"

namespace Vkm::Engine {

/**
 * @brief Opens and closes canvases by their actions: while a menu shows, the one on top closes on its toggleAction or backAction, and otherwise a canvas's toggleAction shows or hides it.
 *
 * A menu is a canvas with pausesGame, so a toggle never opens over one. Closing goes back to the menu that openMenu() hid. Nothing happens while the world is paused or covered. A canvas below a hidden entity stays hidden.
 */
class CanvasToggleSystem : public System {
    public:
        CanvasToggleSystem() = default;
        ~CanvasToggleSystem() override = default;

        CanvasToggleSystem(const CanvasToggleSystem& other) = delete;
        CanvasToggleSystem& operator=(const CanvasToggleSystem& other) = delete;

        CanvasToggleSystem(CanvasToggleSystem && other) = delete;
        CanvasToggleSystem& operator=(CanvasToggleSystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;
};

} // namespace Vkm::Engine

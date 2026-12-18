#pragma once

#include "core/system.h"

namespace Vkm::Engine {

/**
 * @brief Shows or hides a canvas when its toggleAction is pressed, by adding or removing its own Hidden component.
 *
 * Nothing happens while the world is paused or covered. A canvas below a hidden entity stays hidden.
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

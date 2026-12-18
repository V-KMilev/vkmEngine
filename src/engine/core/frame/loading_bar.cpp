#include "core/frame/loading_bar.h"

#include <algorithm>
#include <cmath>

#include "ecs/component/ui/ui_canvas.h"

namespace Vkm::Engine {

namespace {

constexpr float BAR_WIDTH  = 0.32f;  ///< Share of the screen's width, centered.
constexpr float BAR_AT     = 0.8f;   ///< Share of the height down to its top.
constexpr float BAR_HEIGHT = 14.0f;  ///< Reference pixels; its wave stays within it.

} // namespace

LoadingBarRect loadingBar(float width, float height) {
    const float scale = height / UICanvas::REFERENCE_HEIGHT;
    LoadingBarRect bar;
    bar.width  = std::round(width * BAR_WIDTH);
    bar.height = std::max(std::round(BAR_HEIGHT * scale), 2.0f);
    bar.x      = std::round((width - bar.width) * 0.5f);
    bar.y      = std::round(height * BAR_AT);
    return bar;
}

} // namespace Vkm::Engine

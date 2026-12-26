#include "core/host_chrome.h"

#include <algorithm>

#include "vkm_platform/window/window.h"

#include "core/clock.h"

namespace Vkm::Engine {

namespace {

constexpr float MAX_PREVIEW_STEP = 0.1f;  ///< The longest step of a preview, in seconds.

} // namespace

HostChrome::ViewportRect HostChrome::viewportIn(const Platform::Window* window) const {
    if (viewport.width != 0 && viewport.height != 0) return viewport;
    const auto width  = window ? static_cast<uint32_t>(window->width()) : 0u;
    const auto height = window ? static_cast<uint32_t>(window->height()) : 0u;
    return ViewportRect{0, 0, width, height};
}

std::optional<float> HostChrome::previewSeconds(const Clock& clock) const {
    if (!authoring || !effectPreview.playing || !clock.isSimulationStill()) return std::nullopt;
    if (effectPreview.paused) return 0.0f;
    return std::min(clock.deltaTime() * clock.hostScale(), MAX_PREVIEW_STEP);
}

} // namespace Vkm::Engine

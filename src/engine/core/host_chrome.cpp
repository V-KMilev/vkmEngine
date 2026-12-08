#include "core/host_chrome.h"

#include "vkm_platform/window/window.h"

namespace Vkm::Engine {

HostChrome::ViewportRect HostChrome::viewportIn(const Platform::Window* window) const {
    if (viewport.width != 0 && viewport.height != 0) return viewport;
    const auto width  = window ? static_cast<uint32_t>(window->width()) : 0u;
    const auto height = window ? static_cast<uint32_t>(window->height()) : 0u;
    return ViewportRect{0, 0, width, height};
}

} // namespace Vkm::Engine

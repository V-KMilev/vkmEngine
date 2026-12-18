#include "convention/gl_backbuffer.h"

#include "system/render/render_view.h"

namespace Vkm::Engine {

int32_t backbufferBottom(const RenderView& view, int32_t top, int32_t height) {
    return static_cast<int32_t>(view.surfaceHeight) - static_cast<int32_t>(view.viewportY) - top - height;
}

} // namespace Vkm::Engine

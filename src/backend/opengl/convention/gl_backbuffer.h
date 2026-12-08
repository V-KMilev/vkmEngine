#pragma once

#include <cstdint>

namespace Vkm::Engine {

struct RenderView;

/**
 * @brief The bottom edge, in default-framebuffer pixels, of a span of rows of the view's viewport.
 *
 * GL counts rows up from the surface's bottom.
 *
 * @param view   Supplies the viewport rect and the surface's height.
 * @param top    First row, in pixels down from the viewport's top.
 * @param height Rows in the span.
 * @return Its lowest row, counted up from the surface's bottom.
 */
int32_t backbufferBottom(const RenderView& view, int32_t top, int32_t height);

} // namespace Vkm::Engine

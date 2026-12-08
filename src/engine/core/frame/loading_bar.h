#pragma once

namespace Vkm::Engine {

/**
 * @brief The loading bar's rectangle in screen pixels.
 */
struct LoadingBarRect {
    float x      = 0.0f;
    float y      = 0.0f;  ///< Down from the top.
    float width  = 0.0f;
    float height = 0.0f;
};

/**
 * @brief The bar's rectangle on a screen @p width by @p height pixels.
 *
 * @param width  Pixels.
 * @param height Pixels.
 * @return The rectangle.
 */
LoadingBarRect loadingBar(float width, float height);

} // namespace Vkm::Engine

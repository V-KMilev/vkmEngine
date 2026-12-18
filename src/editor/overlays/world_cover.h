#pragma once

namespace Vkm::Engine {

struct EditorContext;
struct LoadingFrame;

/**
 * @brief The editor's loading screen, which covers the view while a world opens.
 *
 * The engine does not draw its own loading screen over the view then (HostChrome::drawsCover).
 */
namespace WorldCover {

/**
 * @brief Draw the cover over the view's rectangle.
 *
 * @param ec      Gives the view's rectangle, the project and the scene that is opening.
 * @param loading The loading screen this frame.
 */
void draw(const EditorContext& ec, const LoadingFrame& loading);

} // namespace WorldCover

} // namespace Vkm::Engine

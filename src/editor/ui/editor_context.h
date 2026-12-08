#pragma once

#include <imgui.h>

#include "editor_core_context.h"

namespace Vkm::Engine {

class AssetUsers;
class PreviewCache;
class RenderSystem;

/**
 * @brief Everything a panel needs for one frame.
 *
 * Every reference is non-owning.
 */
struct EditorContext : EditorCoreContext {
    RenderSystem& renderSystem;
    PreviewCache& previews;
    AssetUsers&   assetUsers;

    ImVec2 viewportPos{};        ///< The top left of the Viewport's content, in screen space. Set before the overlays draw.
    ImVec2 viewportSize{};
    float  viewportHead = 0.0f;  ///< Where the toasts begin, in screen pixels: under the notices at the top of the view.

    bool previewHovered = false;  ///< Set by an asset preview while the pointer is over it, for the next frame's InputSignals.
};

} // namespace Vkm::Engine

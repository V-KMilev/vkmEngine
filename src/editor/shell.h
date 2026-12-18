#pragma once

#include <memory>
#include <optional>

#include "core/graphics.h"
#include "requests.h"
#include "resource/asset_type.h"
#include "session/world_changes.h"
#include "terrain_tool.h"
#include "toasts.h"
#include "view/view_placement.h"

namespace Vkm::Engine {

struct EntityClipboard;

/**
 * @brief What belongs to this run of the editor, and to no world or project. Never saved.
 */
struct Shell {
    Toasts       toasts;
    Requests     requests;
    WorldChanges changes;   ///< The changes of the world that wait for the start of a frame.

    bool editorVisible = true;

    TerrainToolSettings terrainTool;

    std::optional<GraphicsPreset> previewTier;  ///< The quality tier that Render Settings previews in place of the project's, or none.

    ViewAim viewAim;  ///< Where the view looks, for Create. Set every frame.

    std::shared_ptr<const EntityClipboard> entityClipboard;  ///< What Copy and Cut took.

    /**
     * @brief End a preview of a quality tier, so that the project's settings draw again.
     *
     * @param graphics The frame's render settings.
     */
    void endRenderPreview(Graphics& graphics) {
        if (!previewTier) return;
        previewTier.reset();
        graphics.reset();
    }

    /**
     * @brief Ask for an asset's tab in the asset window.
     *
     * @param type The asset's kind.
     * @param key  The slot and generation of its handle.
     */
    void openAssetEditor(AssetType type, StorageIndex key) { requests.post(AssetToEdit{type, key}); }
};

} // namespace Vkm::Engine

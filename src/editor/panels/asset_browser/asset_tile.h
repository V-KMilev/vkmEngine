#pragma once

#include <string>

#include "base/container/storage_index.h"
#include "panels/asset_browser/asset_kinds.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

/// The asset that a dialog is about.
struct AssetTarget {
    AssetType    kind = AssetType::Material;
    StorageIndex key  = {};  ///< With its generation, so that a slot that was used again is not taken for the old asset.
    std::string  name;
    bool         open = false;
};

/// The two dialogs that a tile opens: rename the asset's file, and delete it.
struct FileModals {
    AssetTarget rename;
    AssetTarget deletion;
    char        renameText[128] = {};

    /**
     * @brief Open the rename dialog for the file of an asset. All assets in that file follow the new name.
     *
     * @param kind The kind of the asset.
     * @param key  Its slot, with its generation.
     * @param name The dialog starts with the name of its file.
     */
    void openRename(AssetType kind, StorageIndex key, const std::string& name);
};

/// What all tiles of a grid share in a frame.
struct TileFrame {
    TileContext  context;     ///< What the badges are made from.
    FileModals&  modals;      ///< The dialogs that a tile opens.
    float        face;        ///< The side of a tile's picture, in screen pixels.
    StorageIndex playing;     ///< The asset whose tile plays in this frame, or null.
    float        playedFor;   ///< For how many seconds it has played.
    std::string& unloadable;  ///< The name of an asset that could not be loaded. It is not tried again until the mouse button is released.
    StorageIndex pointed;     ///< Set by the tile under the pointer, when its asset can play.
};

/**
 * @brief Draw one tile: its picture, its caption, its tooltip and its menu. A double-click opens the asset in its editor.
 *
 * @param frame What the tiles of the grid share in this frame.
 * @param kind  The kind of the assets in the grid.
 * @param row   The asset of this tile.
 */
void drawAssetTile(TileFrame& frame, const BrowserKind& kind, const AssetRow& row);

} // namespace Vkm::Engine

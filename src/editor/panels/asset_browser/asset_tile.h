#pragma once

#include <optional>
#include <string>

#include "base/container/storage_index.h"
#include "panels/asset_browser/asset_kinds.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

/// The asset or the prefab that a dialog is about.
struct AssetTarget {
    std::optional<AssetType> kind;         ///< Empty for a prefab, which only its name tells.
    StorageIndex             key  = {};    ///< With its generation, so that a slot that was used again is not taken for the old asset.
    std::string              name;
    bool                     open = false;
};

/// The two dialogs that a tile opens: rename its file, and delete it.
struct FileModals {
    AssetTarget rename;
    AssetTarget deletion;
    char        renameText[128] = {};

    /**
     * @brief Open the rename dialog for the file of an asset or a prefab.
     *
     * All assets in that file follow the new name.
     *
     * @param kind The kind of the asset. Empty for a prefab.
     * @param key  Its slot, with its generation. Null for a prefab.
     * @param name The dialog starts with the name of its file.
     */
    void openRename(std::optional<AssetType> kind, StorageIndex key, const std::string& name);

    /**
     * @brief Draw a tile's menu items for its file: Rename File... and Delete File...
     *
     * @param kind    As for openRename().
     * @param key     As for openRename().
     * @param name    The name of the asset or the prefab.
     * @param playing Whether the game plays, which disables both.
     * @param used    Why the file cannot be deleted, or null when it can.
     */
    void drawItems(
        std::optional<AssetType> kind,
        StorageIndex key,
        const std::string& name,
        bool playing,
        const char* used
    );
};

/**
 * @brief Whether the rename key was pressed for the tile that the pointer is over.
 *
 * Call it only for that tile.
 *
 * @return False while another window has the keys.
 */
bool renameKeyPressed();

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
 * @brief Draw one tile: its picture, its caption, its tooltip and its menu.
 *
 * A double-click opens the asset in its editor.
 *
 * @param frame What the tiles of the grid share in this frame.
 * @param kind  The kind of the assets in the grid.
 * @param row   The asset of this tile.
 */
void drawAssetTile(TileFrame& frame, const BrowserKind& kind, const AssetRow& row);

} // namespace Vkm::Engine

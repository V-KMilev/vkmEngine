#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "base/container/storage_index.h"
#include "panels/asset_browser/asset_kinds.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

struct EditorContext;
struct FileModals;
class ResourceManager;

/// What the list of a kind was made from: the revision of its loaded assets, the revision of the library's names, and the search.
struct ListedAt {
    uint64_t    loaded  = ~0ull;
    uint64_t    library = ~0ull;
    std::string filter;

    bool operator==(const ListedAt& other) const {
        return loaded == other.loaded && library == other.library && filter == other.filter;
    }
};

/**
 * @brief List the assets of @p kind that match @p filter, sorted by name, one row a file: the loaded ones, and those that are only in @p library.
 *
 * @param kind      The kind to list.
 * @param resources Holds the loaded assets.
 * @param library   The names of the project's assets of this kind. One that is loaded too is listed once.
 * @param filter    What was typed in the search. An empty one matches every asset but the levels of a mesh (listsAsset).
 * @param out       Receives the rows. What was in it is removed.
 */
void listRows(
    const BrowserKind& kind,
    const ResourceManager& resources,
    const std::vector<std::string>& library,
    const char* filter,
    std::vector<AssetRow>& out
);

/// How many rows listRows() gives for the same arguments, without keeping them.
size_t countRows(
    const BrowserKind& kind,
    const ResourceManager& resources,
    const std::vector<std::string>& library,
    const char* filter
);

/// What the Asset Browser gives its grid in each frame.
struct GridView {
    const std::vector<std::string>& library;     ///< The names of the project's assets of the kind.
    uint64_t                        libraryAt;   ///< The revision that the names were read at.
    const char*                     filter;      ///< What was typed in the search.
    bool                            unusedOnly;  ///< Whether to show only the assets that nothing uses.
    float                           face;        ///< The side of a tile's picture, in screen pixels.
};

/// The grid of one asset kind in the Asset Browser.
class AssetGrid {
    public:
        AssetGrid() = default;
        ~AssetGrid() = default;

        AssetGrid(const AssetGrid& other) = delete;
        AssetGrid& operator=(const AssetGrid& other) = delete;

        AssetGrid(AssetGrid && other) = delete;
        AssetGrid& operator=(AssetGrid && other) = delete;

    public:
        /**
         * @brief Draw the tiles of the kind, or a text when there are none to show.
         *
         * @param ec     The editor context.
         * @param kind   The kind to show.
         * @param view   The library, the search and the size of the tiles.
         * @param modals The dialogs that a tile's menu opens.
         * @return Whether the button of the empty grid was pressed, which stands for the kind's action.
         */
        bool draw(EditorContext& ec, const BrowserKind& kind, const GridView& view, FileModals& modals);

    private:
        /// List the assets again when the kind, its loaded assets, the library or the search has changed.
        void list(EditorContext& ec, const BrowserKind& kind, const GridView& view);

        /**
         * @brief Pick the rows to draw: all of them, or those that nothing uses.
         *
         * An asset that is not loaded counts as unused.
         */
        void pickShown(EditorContext& ec, const BrowserKind& kind, bool unusedOnly);

        /**
         * @brief Find out which map of a material each texture is used as.
         *
         * Done again when a material has changed, but not in each frame of a drag.
         */
        void readRoles(EditorContext& ec, const BrowserKind& kind);

        /// Draw the tiles, and note the one under the pointer, which plays in the next frame.
        void drawTiles(EditorContext& ec, const BrowserKind& kind, float face, FileModals& modals);

    private:
        std::vector<AssetRow> m_rows;                           ///< Sorted.
        std::vector<size_t>   m_shown;                          ///< The indices in m_rows of the rows to draw, in order.
        ListedAt              m_listedAt;                       ///< What m_rows was made from.
        AssetType             m_listedKind = AssetType::Count;  ///< The kind of the assets in m_rows.

        std::string m_unloadable;  ///< The name of an asset that could not be loaded. It is not tried again until the mouse button is released.

        std::unordered_map<uint32_t, const char*> m_roles;        ///< By a texture's slot: the map that a material uses it as, a label of MATERIAL_MAPS.
        uint64_t                                  m_rolesAt = 0;  ///< The revision of the materials when m_roles was filled. 0 before that.

        StorageIndex m_playing;             ///< The asset whose tile had the pointer in the last frame, if its kind can play (picturePlays).
        double       m_playingSince = 0.0;  ///< When the pointer came to that tile, as ImGui's time in seconds.
};

} // namespace Vkm::Engine

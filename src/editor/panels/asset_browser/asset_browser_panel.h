#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "panels/asset_browser/asset_grid.h"
#include "panels/asset_browser/asset_kinds.h"
#include "panels/asset_browser/asset_tile.h"
#include "preview/asset_pictures.h"
#include "ui/file_picker.h"
#include "ui/style/editor_style.h"
#include "resource/asset_type.h"
#include "resource/handle.h"

namespace Vkm::Engine {

struct BrowserKind;
struct EditorContext;
struct EditorState;
class ResourceManager;
class Scene;
struct EntityId;

/**
 * @brief The Asset Browser: a list of the asset kinds (AssetType) and the prefabs, and the project's assets of the chosen kind, loaded or not.
 */
class AssetBrowserPanel {
    public:
        AssetBrowserPanel() = default;
        ~AssetBrowserPanel() = default;

        AssetBrowserPanel(const AssetBrowserPanel& other) = delete;
        AssetBrowserPanel& operator=(const AssetBrowserPanel& other) = delete;

        AssetBrowserPanel(AssetBrowserPanel && other) = delete;
        AssetBrowserPanel& operator=(AssetBrowserPanel && other) = delete;

    public:
        /**
         * @brief Draw the whole panel into the current window.
         *
         * @param ec The editor context.
         */
        void draw(EditorContext& ec);

    private:
        // The range of the tile size, in design pixels.
        static constexpr float MIN_CELL    = 64.0f;
        static constexpr float MAX_CELL    = 200.0f;
        static constexpr float CELL_STEP   = 8.0f;    ///< For one step of the mouse wheel.
        static constexpr float SIZE_SLIDER = 104.0f;  ///< The width of the slider.

    private:
        /// A prefab of the project, with what its tile shows.
        struct PrefabTile {
            std::string                     path;             ///< Its file, relative to the project's root.
            std::string                     caption;          ///< The name of its file without the extension.
            std::filesystem::file_time_type written;          ///< As of the listing. A prefab that was written since is read again.
            PrefabFigure                    figure;
            bool                            figured = false;  ///< Whether `figure` was built.
        };

        /// How many assets of a kind match the search.
        struct KindCount {
            ListedAt at;         ///< What they were counted at.
            size_t   count = 0;
        };

        /**
         * @brief The names of all the project's assets of @p type, loaded or not: those of the asset table and the files under `assets/`.
         *
         * @param ec   The editor context, whose cook holds the list of files.
         * @param type The names of each kind are cached separately.
         * @return The names, sorted.
         */
        const std::vector<std::string>& libraryNames(EditorContext& ec, AssetType type);

        void drawRail(EditorContext& ec);

        /**
         * @brief Count the assets of one kind again, if there is one whose count is out of date.
         *
         * One in a frame, because a cook or an import can change the names in many frames in a row.
         *
         * @param ec The editor context.
         */
        void countKind(EditorContext& ec);

        /**
         * @brief List the project's prefabs again when they may have changed.
         *
         * Not while a gesture adds to the history, because it reads the disk.
         *
         * @param ec The editor context, whose assets and history tell when to list again.
         */
        void listPrefabs(EditorContext& ec);

        /**
         * @brief Draw a tile for each prefab.
         *
         * @param ec The editor context.
         */
        void drawPrefabs(EditorContext& ec);

        /**
         * @brief Draw the tile of one prefab.
         *
         * Dragging it or double-clicking it places an instance.
         *
         * @param ec     The editor context.
         * @param prefab Its figure is built here when that is needed and @p mayBuild is true.
         * @param face   The side of the tile's picture, in screen pixels.
         * @return Whether a figure was built.
         */
        bool drawPrefabTile(EditorContext& ec, PrefabTile& prefab, float face, bool mayBuild);

        /// Draw the menu of the tile of the prefab in the file @p path.
        void drawPrefabMenu(EditorContext& ec, const std::string& path);

        /**
         * @brief Run the action of @p kind: create a new asset, or open the picker that imports one.
         *
         * @param ec   Takes the new asset or the request for the import.
         * @param kind The kind that is shown.
         */
        void runVerb(EditorContext& ec, const BrowserKind& kind);
        void drawToolbar(EditorContext& ec);

        /// Draw the tiles of the chosen kind (AssetGrid).
        void drawGrid(EditorContext& ec);

        void drawRenameModal(EditorContext& ec);
        void drawDeleteModal(EditorContext& ec);

        /**
         * @brief Open the picker for files to import.
         *
         * @param title      The dialog's title.
         * @param extensions The files to list, as FilePicker::Options::extensions.
         * @param formats    What the line above the list says of them.
         */
        void openImport(const char* title, std::vector<std::string> extensions, const std::string& formats);

        /// Import the files that were picked (FileImport::importFiles).
        void serviceImport(EditorContext& ec);

        /// Open the picker for a folder of maps that a material is built from.
        void openMaterialFolder();

        /**
         * @brief When a folder was picked, build a material from it and open it in its editor.
         *
         * A toast says when that fails.
         *
         * @param ec The editor context.
         */
        void serviceMaterialFolder(EditorContext& ec);

    private:
        std::optional<AssetType> m_kind = AssetType::Material;  ///< The chosen kind. Empty while the prefabs are shown.

        float m_cell       = EditorStyle::TILE;  ///< The side of a tile's picture, in design pixels.
        bool  m_unusedOnly = false;              ///< Whether only the assets that nothing uses are shown.
        char  m_filter[64] = {};                 ///< The text of the search.

        // Two, so that a folder of maps is never taken for a file to import.
        FilePicker m_importPicker;
        FilePicker m_folderPicker;

        FileModals m_modals;
        AssetGrid  m_grid;

        // For each kind, the names that libraryNames returns, and the revisions they were read at, as one number plus one. 0 means never read.
        std::array<std::vector<std::string>, static_cast<size_t>(AssetType::Count)> m_library;  ///< Each list is sorted.
        std::array<uint64_t, static_cast<size_t>(AssetType::Count)>                 m_libraryAt{};

        std::array<KindCount, static_cast<size_t>(AssetType::Count)> m_counts;         ///< By the kind's place in BROWSER_KINDS.
        size_t                                                       m_countNext = 0;  ///< The kind that countKind() looks at first, so that one that changes in every frame holds up no other.

        std::vector<PrefabTile>                m_prefabs;    ///< Sorted by path.
        std::vector<size_t>                    m_shown;      ///< The indices in m_prefabs of those that match the search, in order.
        std::optional<std::array<uint64_t, 2>> m_prefabsAt;  ///< The resources' epoch and the undo history's revision when m_prefabs was listed. Empty before the first time.
};

} // namespace Vkm::Engine

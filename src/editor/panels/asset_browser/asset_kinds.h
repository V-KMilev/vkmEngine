#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

#include "base/container/storage_index.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

struct EditorContext;
class ResourceManager;

/// One asset as the grid needs it, without its C++ type.
struct AssetRow {
    StorageIndex key;
    std::string  name;            ///< A copy, because loading an asset while the grid is drawn can move the names of all others in memory.
    uint64_t     version = 0;
    bool         loaded  = true;  ///< If not, the asset is only in the library, and `key` is null.
    uint64_t     picture = 0;     ///< For an asset that is not loaded, the key of its kept picture (PreviewCache::libraryKey).
};

using RowSink = std::function<void(const AssetRow&)>;

/// What the badge of a tile is made from.
struct TileContext {
    EditorContext&                                   ec;
    const std::unordered_map<uint32_t, const char*>& roles;  ///< By a texture's slot: the map that a material uses it as.
};

/// The facts about an asset in the tooltip of its tile.
struct DetailText {
    char buf[256] = {};
};

/**
 * @brief What the Asset Browser needs to know about one kind of asset.
 *
 * `rows`, `revision`, `detail` and `find` are never null.
 */
struct BrowserKind {
    /// What the main action of a kind does.
    enum class Verb { NewMaterial, NewTerrain, ImportModel, ImportTexture, ImportSound, ImportFont };

    /// Shown while the project has no asset of the kind.
    struct Empty {
        const char* title  = "";  ///< The headline.
        const char* detail = "";  ///< Says how to get one.
    };

    /// The main action of the kind.
    struct Action {
        const char* label = "";                 ///< The text of the button.
        const char* hint  = "";                 ///< The tooltip.
        Verb        verb  = Verb::NewMaterial;
    };

    /// The item of a tile's menu that assigns the asset to the selected entity.
    struct Assign {
        const char* label = nullptr;  ///< Null for a kind that cannot be assigned to an entity.
        const char* hint  = nullptr;  ///< What the user must do when the item is disabled.
    };

    using RowsFn     = void (*)(const ResourceManager&, const RowSink&);
    using RevisionFn = uint64_t (*)(const ResourceManager&);
    using DetailFn   = DetailText (*)(const ResourceManager&, StorageIndex);
    using BadgeFn    = const char* (*)(const TileContext&, StorageIndex);
    using FindFn     = StorageIndex (*)(const ResourceManager&, const std::string&);

    AssetType   type     = AssetType::Count;
    const char* label    = "";
    Empty       empty;
    Action      action;
    Assign      assign;
    RowsFn      rows     = nullptr;
    RevisionFn  revision = nullptr;  ///< Moves with every change of the kind's loaded assets (ResourceManager::revision).
    DetailFn    detail   = nullptr;  ///< The facts about a loaded asset for its tooltip.
    FindFn      find     = nullptr;  ///< Finds a loaded asset by its name. Returns a null key when there is none.
    BadgeFn     badge    = nullptr;  ///< A word for the corner of the tile, when the picture alone does not say what the asset holds. Null for a kind without badges.
};

/// The texts of the Prefabs row, which comes after the asset kinds.
struct PrefabsRow {
    static constexpr const char* LABEL        = "Prefabs";
    static constexpr const char* EMPTY_TITLE  = "No prefabs yet";
    static constexpr const char* EMPTY_DETAIL = "Right-click an entity and Save as Prefab to make one.";
};

/// One for each AssetType, in the order in which the panel lists them.
extern const BrowserKind BROWSER_KINDS[static_cast<size_t>(AssetType::Count)];

/**
 * @brief Find the kind of @p type.
 *
 * @param type Any value, because it can come from the bytes of a drag's payload.
 * @return The kind, or null when the value is not a type.
 */
const BrowserKind* kindOf(AssetType type);

} // namespace Vkm::Engine

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "asset_labels.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "resource/asset_ref.h"
#include "resource/asset_type.h"
#include "resource/resource_manager.h"
#include "toasts.h"
#include "ui/asset/asset_drag.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

class PreviewCache;

/// One tile in an asset slot's list.
struct SlotTile {
    StorageIndex key;               ///< Null for "none" and for an asset that is not loaded.
    std::string  name;              ///< The asset's full name.
    uint64_t     version  = 0;      ///< The loaded asset's Resource::version.
    bool         selected = false;
};

/**
 * @brief Begin the combo of an asset slot, as beginCombo does.
 *
 * @param id      The combo's id.
 * @param preview What the closed slot shows.
 * @param glyph   The icon of the slot's asset type.
 * @param mixed   Not 0 when the selection's slots differ.
 * @return Whether the list is open.
 */
bool beginSlotTiles(const char* id, const char* preview, EditorIcon glyph, MixedParts mixed);

/**
 * @brief Draw the open list of an asset slot: a search field and the tiles that match it.
 *
 * The levels of a mesh are left out (listsAsset), but for those of the mesh whose level the slot holds.
 *
 * @param type      The slot's asset type.
 * @param previews  The cache of the tiles' pictures.
 * @param resources Holds the loaded assets.
 * @param tiles     The first one stands for "none".
 * @return The index of the tile picked this frame, or -1.
 */
int slotTiles(
    AssetType type,
    PreviewCache& previews,
    ResourceManager& resources,
    const std::vector<SlotTile>& tiles
);

/// How to draw an asset slot's row.
struct AssetSlot {
    const char* id    = nullptr;
    const char* label = nullptr;  ///< Null when the caller has drawn it.
    MixedParts  mixed = 0;        ///< Not 0 when the selection's slots differ. Picking the active entity's own asset is then a change.
};

/**
 * @brief Draw an asset slot: a row that picks which asset a reference names, or none.
 *
 * An asset can also be dropped on it.
 *
 * @param slot      How to draw the row.
 * @param resources Supplies the loaded assets, and receives one loaded from the library.
 * @param previews  The cache of the tiles' pictures.
 * @param toasts    Receives a message when a library asset fails to load.
 * @param ref       Written on a pick or a drop.
 * @return Whether @p ref was written this frame.
 */
template <typename Asset>
bool pickAsset(
    const AssetSlot& slot,
    ResourceManager& resources,
    PreviewCache& previews,
    Toasts& toasts,
    AssetRef<Asset>& ref
) {
    constexpr AssetType TYPE = ASSET_TYPE<Asset>;
    const Asset* current = resources.tryGet(ref);
    const bool lost = !current && !ref.missingName.empty();
    std::string preview = "(none)";
    if (current) preview = assetCaption(current->name());
    if (lost) preview = assetCaption(ref.missingName.str()) + " (not found)";
    if (slot.label) drawPropertyLabel(slot.label);
    ImGui::SetNextItemWidth(-1.0f);
    const char* shown = preview.empty() ? "(unnamed)" : preview.c_str();
    int chosen = -1;
    std::vector<SlotTile> tiles;
    if (beginSlotTiles(slot.id, shown, assetIcon(TYPE), slot.mixed)) {
        tiles.push_back({{}, {}, 0, !ref && !lost});
        resources.forEachOfType<Asset>([&](Handle<Asset> h, const Asset& a) {
            if (!a.isHidden()) tiles.push_back({h.key, a.name(), a.version(), ref == h});
        });
        for (const std::string& name : AssetFolder::project().namesOf(TYPE)) {
            if (!resources.findByName<Asset>(name)) tiles.push_back({{}, name});
        }
        chosen = slotTiles(TYPE, previews, resources, tiles);
        ImGui::EndCombo();
    }
    if (current) ImGui::SetItemTooltip("%s", current->name().c_str());
    if (lost) ImGui::SetItemTooltip("%s", ref.missingName.str().c_str());

    bool picked = false;
    if (ImGui::BeginDragDropTarget()) {
        const std::optional<AssetDrag> drag = peekAssetDrag();
        if (drag && drag->type == TYPE && resources.tryGet(Handle<Asset>{drag->key})) {
            if (ImGui::AcceptDragDropPayload(ASSET_DRAG) && (
                slot.mixed != 0 || ref != Handle<Asset>{drag->key}
            )) {
                ref    = Handle<Asset>{drag->key};
                picked = true;
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (chosen < 0) return picked;
    if (chosen == 0) {
        ref = {};
        return true;
    }
    const SlotTile& row = tiles[static_cast<size_t>(chosen)];
    if (row.key) {
        ref = Handle<Asset>{row.key};
        return true;
    }
    if (!loadAsset(TYPE, row.name, resources)) {
        toasts.push(ToastKind::Error, "Could not load " + row.name);
        return picked;
    }
    ref = resources.findByName<Asset>(row.name);
    return true;
}

} // namespace Vkm::Engine

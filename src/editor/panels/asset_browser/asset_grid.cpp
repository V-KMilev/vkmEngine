#include "panels/asset_browser/asset_grid.h"

#include <algorithm>

#include <imgui.h>

#include "actions/asset_users.h"
#include "asset_labels.h"
#include "core/frame_context.h"
#include "editor_state.h"
#include "panels/asset_browser/asset_tile.h"
#include "preview/preview_cache.h"
#include "resource/asset/material_asset.h"
#include "resource/resource_manager.h"
#include "ui/asset/asset_search.h"
#include "ui/asset/material_maps.h"
#include "ui/editor_context.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/surfaces.h"

namespace Vkm::Engine {
        if (!listsAsset(row.name, filter)) return;

void listRows(
    const BrowserKind& kind,
    const ResourceManager& resources,
    const std::vector<std::string>& library,
    const char* filter,
    std::vector<AssetRow>& out
) {
    out.clear();
    kind.rows(resources, [&](const AssetRow& row) {
        if (!matchesFilter(row.name.c_str(), filter)) return;
        // A file read for two uses is two textures of one name. Its tile shows the one read as color, which a name finds.
        const StorageIndex found = kind.find(resources, row.name);
        if (!found || found == row.key) out.push_back(row);
    });
    for (const std::string& name : library) {
        if (!matchesFilter(name.c_str(), filter)) continue;
        out.push_back(AssetRow{{}, name, 0, false, PreviewCache::libraryKey(kind.type, name)});
    }
    // One tile a file. Stable, so a loaded row stays ahead of the library's.
    const auto byName   = [](const AssetRow& a, const AssetRow& b) { return a.name < b.name; };
    const auto sameFile = [](const AssetRow& a, const AssetRow& b) { return a.name == b.name; };
    std::stable_sort(out.begin(), out.end(), byName);
    out.erase(std::unique(out.begin(), out.end(), sameFile), out.end());
}

bool AssetGrid::draw(EditorContext& ec, const BrowserKind& kind, const GridView& view, FileModals& modals) {
    // Tried again in the next gesture, and not in each frame of the same drag.
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_unloadable.clear();

    list(ec, kind, view);
    if (m_rows.empty() && view.filter[0]) {
        nothingMatches();
        return false;
    }
    if (m_rows.empty()) {
        emptyStateHeading(assetIcon(kind.type), kind.empty.title, kind.empty.detail, 1);
        return emptyStateAction(kind.action.label);
    }
    pickShown(ec, kind, view.unusedOnly);
    if (m_shown.empty()) {
        ImGui::TextDisabled("Everything here is in use.");
        return false;
    }
    readRoles(ec, kind);
    drawTiles(ec, kind, view.face, modals);
    return false;
}

void AssetGrid::list(EditorContext& ec, const BrowserKind& kind, const GridView& view) {
    const ListedAt listed{ec.frame.resources.revision(), view.libraryAt, view.filter};
    if (listed != m_listedAt || kind.type != m_listedKind) {
        listRows(kind, ec.frame.resources, view.library, view.filter, m_rows);
        m_listedAt   = listed;
        m_listedKind = kind.type;
        // A loaded asset has a picture of its own.
        for (const AssetRow& row : m_rows) {
            if (row.loaded) ec.previews.evict(PreviewCache::libraryKey(kind.type, row.name));
        }
    }
}

void AssetGrid::pickShown(EditorContext& ec, const BrowserKind& kind, bool unusedOnly) {
    const AssetUsers::Kind& use = ec.assetUsers.of(ec, kind.type);
    m_shown.clear();
    for (size_t i = 0; i < m_rows.size(); ++i) {
        const AssetRow& row = m_rows[i];
        if (!unusedOnly || !row.loaded || !use.isUsed(row.key.index)) m_shown.push_back(i);
    }
}

void AssetGrid::readRoles(EditorContext& ec, const BrowserKind& kind) {
    const ResourceManager& resources = ec.frame.resources;
    const uint64_t rolesAt = resources.revision<MaterialAsset>();
    const bool midGesture = ec.state.document.commands.inGesture() && m_rolesAt != 0;
    if (kind.type != AssetType::Texture || midGesture || m_rolesAt == rolesAt) return;
    m_roles.clear();
    resources.forEachOfType<MaterialAsset>([&](MaterialHandle, const MaterialAsset& material) {
        for (const MaterialMap& map : MATERIAL_MAPS) {
            if (const TextureHandle bound = material.*map.member) m_roles.emplace(bound.id(), map.label);
        }
    });
    m_rolesAt = rolesAt;
}

void AssetGrid::drawTiles(EditorContext& ec, const BrowserKind& kind, float face, FileModals& modals) {
    // A tile that plays gets the one preview that can be drawn in this frame.
    if (m_playing) ec.previews.reserve();
    const float playedFor = static_cast<float>(ImGui::GetTime() - m_playingSince);
    TileFrame   frame{TileContext{ec, m_roles}, modals, face, m_playing, playedFor, m_unloadable, {}};
    tileGrid(static_cast<int>(m_shown.size()), face, [&](int i) {
        drawAssetTile(frame, kind, m_rows[m_shown[static_cast<size_t>(i)]]);
    });

    // A tile plays from the start each time the pointer comes to it.
    if (frame.pointed != m_playing) {
        if (!frame.pointed) ec.previews.stopPlaying();
        m_playing      = frame.pointed;
        m_playingSince = ImGui::GetTime();
    }
}

} // namespace Vkm::Engine

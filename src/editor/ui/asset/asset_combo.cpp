#include "ui/asset/asset_combo.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

#include "ecs/component/render/lod.h"
#include "preview/asset_pictures.h"
#include "preview/preview_cache.h"
#include "ui/asset/asset_search.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

constexpr int SLOT_COLUMNS = 5;
constexpr int SLOT_ROWS    = 4;

} // namespace

bool beginSlotTiles(const char* id, const char* preview, EditorIcon glyph, MixedParts mixed) {
    // ImGui keeps a combo's list at least as wide as the combo.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float face   = EditorStyle::px(EditorStyle::TILE);
    const float across = SLOT_COLUMNS * face + (SLOT_COLUMNS - 1) * style.ItemSpacing.x;
    const float row    = face + ImGui::GetTextLineHeightWithSpacing() + style.ItemSpacing.y;
    const float search = ImGui::GetFrameHeightWithSpacing() + style.ItemSpacing.y;
    const float width  = std::max(
        ImGui::CalcItemWidth(),
        across + style.WindowPadding.x * 2.0f + style.ScrollbarSize
    );
    const float height = style.WindowPadding.y * 2.0f + search + SLOT_ROWS * row;
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, height));
    return beginCombo(id, preview, glyph, mixed);
}

int slotTiles(
    AssetType type,
    PreviewCache& previews,
    ResourceManager& resources,
    const std::vector<SlotTile>& tiles
) {
    const char* needle   = listSearch();
    const bool searching = needle[0] != '\0';
    // A slot that holds a level, as those of an LOD do, lists all the levels of that mesh.
    const auto held = std::find_if(tiles.begin(), tiles.end(), [](const SlotTile& row) { return row.selected; });
    const std::string_view leveled = held == tiles.end() ? std::string_view() : LOD::levelSource(held->name);
    std::vector<int> shown;
    shown.reserve(tiles.size());
    for (size_t i = 0; i < tiles.size(); ++i) {
        // A search never finds the tile for "none".
        const bool matches = i == 0 ? !searching : listsAsset(tiles[i].name, needle, leveled);
        if (matches) shown.push_back(static_cast<int>(i));
    }
    if (shown.empty()) nothingMatches();

    int picked = -1;
    const float face = EditorStyle::px(EditorStyle::TILE);
    tileGrid(static_cast<int>(shown.size()), face, [&](int k) {
        const int i = shown[static_cast<size_t>(k)];
        const SlotTile& row = tiles[static_cast<size_t>(i)];
        const bool none   = i == 0;
        const bool loaded = !none && row.key;
        // A faint icon means that the picture is being made.
        TileFace look;
        look.glyph = none ? EditorIcon::None : assetIcon(type);
        bool coming = loaded;
        if (loaded) {
            look.picture = assetPicture(previews, resources, type, row.key, row.version);
        } else if (!none) {
            const uint64_t kept = PreviewCache::libraryKey(type, row.name);
            look.picture = previews.libraryPicture(kept, type, row.name);
            coming       = previews.coming(kept);
        }
        if (!look.picture && coming) look.tint.w = FAINT_GLYPH;

        ImGui::PushID(i);
        ImGui::BeginGroup();
        if (tile("tile", look, face, row.selected)) picked = i;
        if (!none && !loaded) {
            ImGui::SetItemTooltip("%s\nNot loaded yet: picking it loads it", row.name.c_str());
        } else if (!none) {
            ImGui::SetItemTooltip("%s", row.name.c_str());
        }
        const std::string caption = none ? std::string("None") : assetCaption(row.name);
        clippedLine(caption.c_str(), face, !none && !loaded);
        if (!none) ImGui::SetItemTooltip("%s", row.name.c_str());
        ImGui::EndGroup();
        ImGui::PopID();
    });
    if (picked >= 0) ImGui::CloseCurrentPopup();
    return picked;
}

} // namespace Vkm::Engine

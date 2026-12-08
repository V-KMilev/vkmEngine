#include "panels/terrain_editor_panel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>

#include "undo/asset_commands.h"
#include "base/reflect/enum_names.h"
#include "core/system.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/scene.h"
#include "actions/create_entity.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "ui/editor_keys.h"
#include "terrain_tool.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "preview/asset_pictures.h"
#include "system/render/editor_render_hooks.h"
#include "system/terrain/terrain_brush.h"
#include "ui/asset/asset_combo.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"
#include "entity_labels.h"
#include "asset_labels.h"

namespace Vkm::Engine {

namespace {

// All members are named, so that this stops compiling when TerrainFoliage gets another one.
TerrainFoliage settingsOf(const TerrainFoliage& layer) {
    const auto& [parts, density, perSquareMeter, minScale, maxScale, maxDistance, seed, castShadows] = layer;
    static_cast<void>(density);
    TerrainFoliage plant;
    plant.parts          = parts;
    plant.perSquareMeter = perSquareMeter;
    plant.minScale       = minScale;
    plant.maxScale       = maxScale;
    plant.maxDistance    = maxDistance;
    plant.seed           = seed;
    plant.castShadows    = castShadows;
    return plant;
}

struct ToolTile {
    TerrainTool tool;
    EditorIcon  icon;
};
constexpr ToolTile TOOLS[] = {
    {TerrainTool::Raise,   EditorIcon::Raise},
    {TerrainTool::Lower,   EditorIcon::Lower},
    {TerrainTool::Smooth,  EditorIcon::Smooth},
    {TerrainTool::Flatten, EditorIcon::Flatten},
    {TerrainTool::Paint,   EditorIcon::Paint},
    {TerrainTool::Plants,  EditorIcon::Plants},
};

constexpr int PROFILE_SAMPLES = 48;  ///< Segments in the curve of the brush's profile.

// In design pixels.
constexpr float TOOL_LEAST     = 56.0f;  ///< The smallest side of a tool's tile in a row of six. A narrower panel has rows of three.
constexpr float TOOL_MOST      = 64.0f;  ///< The largest side of a tool's tile.
constexpr float TILE_LEAST     = 64.0f;  ///< The smallest side of a layer's or a plant's tile.
constexpr float TILE_MOST      = 96.0f;  ///< The largest side of a layer's or a plant's tile.
constexpr float PROFILE_HEIGHT = 34.0f;

constexpr ImVec4 NO_MATERIAL_TINT = ImVec4(0.5f, 0.5f, 0.5f, 1.0f);  ///< For the tile of a layer without a material.

GpuTextureId albedoPicture(PreviewCache& previews, ResourceManager& resources, MaterialHandle handle) {
    const MaterialAsset* material = resources.tryGet(handle);
    const TextureAsset*  albedo   = material ? resources.tryGet(material->albedoTexture) : nullptr;
    if (!albedo) return 0;
    return assetPicture(
        previews,
        resources,
        AssetType::Texture,
        material->albedoTexture.key,
        albedo->version()
    );
}

ImVec4 albedoTint(const ResourceManager& resources, MaterialHandle handle) {
    const MaterialAsset* material = resources.tryGet(handle);
    if (!material) return NO_MATERIAL_TINT;
    return ImVec4(material->albedo.r, material->albedo.g, material->albedo.b, 1.0f);
}

float tileEdge(float least, int& columns) {
    const float gap   = ImGui::GetStyle().ItemSpacing.x;
    const float avail = ImGui::GetContentRegionAvail().x;
    columns = std::max(1, static_cast<int>((avail + gap) / (least + gap)));
    return std::floor((avail - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns));
}

bool addTile(const char* id, float face) {
    TileFace add;
    add.glyph  = EditorIcon::Plus;
    add.tint.w = 0.6f;
    const bool clicked = tile(id, add, face, false, "Add");
    ImGui::SetItemTooltip("Add a plant layer");
    return clicked;
}

bool plantTile(EditorContext& ec, const TerrainFoliage& plant, size_t f, const char* id, float face) {
    ResourceManager& resources = ec.frame.resources;
    const TerrainToolSettings& brush = ec.state.shell.terrainTool;
    const MaterialHandle material = plant.parts.empty() ? MaterialHandle{} : plant.parts[0].material;
    const MeshHandle meshName = plant.parts.empty() ? MeshHandle{} : plant.parts[0].mesh;
    const MeshAsset* mesh = resources.tryGet(meshName);
    const MaterialAsset* look = resources.tryGet(material);
    const std::string caption = mesh ? assetShortName(mesh->name()) : std::string("(no mesh)");
    const std::string tip     = (mesh ? mesh->name() : std::string("No mesh")) + "\n"
        + (look ? look->name() : std::string("No material")) + "\nClick to grow it";
    char number[24];
    std::snprintf(number, sizeof(number), "%zu", f + 1);
    TileFace shown;
    shown.picture = albedoPicture(ec.previews, resources, material);
    shown.glyph   = EditorIcon::Plants;
    shown.tint    = albedoTint(resources, material);
    shown.badge   = number;
    const bool on      = brush.tool == TerrainTool::Plants && brush.foliage == f;
    const bool clicked = tile(id, shown, face, on, caption.c_str());
    ImGui::SetItemTooltip("%s", tip.c_str());
    return clicked;
}

} // namespace

void TerrainEditorPanel::draw(EditorContext& ec) {
    const Scene& scene = ec.world();
    ResourceManager& resources = ec.frame.resources;
    EditorState& state = ec.state;

    // When no terrain is chosen, take the first one in the scene.
    if (!terrainToolTarget(ec)) {
        EntityId first{};
        scene.forEach<Terrain>([&](EntityId id, const Terrain&) {
            if (!first && scene.has<Transform>(id)) first = id;
        });
        state.document.terrainTarget = first;
    }
    const EntityId target = terrainToolTarget(ec);
    if (!target) {
        drawEmptyState(ec);
        return;
    }
    const Terrain& component    = scene.get<Terrain>(target);
    const TerrainAsset* terrain = resources.tryGet(component.terrain);
    if (!terrain) {
        drawTargetRow(ec, nullptr);
        cardNote(Note::Danger, "This entity's Terrain names no terrain asset: pick one on its Terrain card.");
        return;
    }

    drawTargetRow(ec, terrain);
    ImGui::Spacing();
    drawTools(ec);
    ImGui::Spacing();
    drawBrush(ec, *terrain);

    // Applied together at the end, as one undo step.
    Edits edits;
    ImGui::Spacing();
    drawLayers(ec, *terrain, edits);
    ImGui::Spacing();
    drawPlants(ec, *terrain, edits);
    ImGui::Spacing();
    drawGrid(*terrain, edits);
    if (!edits.empty()) {
        const auto all = [&](TerrainAsset& live) {
            for (const auto& edit : edits) edit(live);
        };
        TerrainEditCommand::apply(resources, state.document.commands, component.terrain, all, "Edit Terrain");
    }
}

void TerrainEditorPanel::drawEmptyState(EditorContext& ec) {
    emptyStateHeading(
        EditorIcon::Terrain,
        "No terrain in the scene",
        "A terrain is ground to sculpt, paint and plant.",
        1
    );
    if (emptyStateAction("Create Terrain")) {
        const EntityId made = EditorActions::createEntity(ec, EditorActions::EntityKind::Terrain);
        ec.state.document.selection.select(made);
    }
}

void TerrainEditorPanel::drawTargetRow(EditorContext& ec, const TerrainAsset* terrain) {
    const Scene& scene    = ec.world();
    EditorState& state    = ec.state;
    const EntityId target = state.document.terrainTarget;

    const float  gap    = ImGui::GetStyle().ItemSpacing.x;
    const char*  select = "Select";
    const float  button = ImGui::CalcTextSize(select).x + 2.0f * ImGui::GetStyle().FramePadding.x;
    const ImVec2 at     = ImGui::GetCursorScreenPos();
    const float  icon   = ImGui::GetFrameHeight();
    ImGui::Dummy(ImVec2(icon, icon));
    drawEditorIcon(
        ImGui::GetWindowDrawList(),
        EditorIcon::Terrain,
        ImVec2(at.x + icon * 0.5f, at.y + icon * 0.5f),
        icon * 0.36f,
        ImGui::GetColorU32(ImGuiCol_Text)
    );
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - button - gap);
    if (beginCombo("##TerrainTarget", entityName(scene, target))) {
        scene.forEach<Terrain>([&](EntityId id, const Terrain&) {
            ImGui::PushID(static_cast<int>(id.slot()));
            if (ImGui::Selectable(entityName(scene, id), id == target)) state.document.terrainTarget = id;
            ImGui::PopID();
        });
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button(select)) state.document.selection.select(target);
    if (terrain) {
        ImGui::TextDisabled(
            "%u x %u vertices over %.0f m, %.2f m apart",
            terrain->resolution,
            terrain->resolution,
            terrain->size,
            terrain->spacing()
        );
    }
}

void TerrainEditorPanel::drawTools(EditorContext& ec) {
    TerrainToolSettings& brush = ec.state.shell.terrainTool;
    sectionLabel("Tools");

    // Six tiles in a row or three, so that every row is full.
    const float gap     = ImGui::GetStyle().ItemSpacing.x;
    const float avail   = ImGui::GetContentRegionAvail().x;
    const int   columns = avail >= 6.0f * EditorStyle::px(TOOL_LEAST) + 5.0f * gap ? 6 : 3;
    const float gaps    = gap * static_cast<float>(columns - 1);
    const float fill    = std::floor((avail - gaps) / static_cast<float>(columns));
    const float face    = std::min(fill, EditorStyle::px(TOOL_MOST));
    for (size_t t = 0; t < std::size(TOOLS); ++t) {
        const ToolTile& tool = TOOLS[t];
        const bool on = brush.tool == tool.tool;
        if (t % static_cast<size_t>(columns) != 0) ImGui::SameLine();
        TileFace look;
        look.glyph = tool.icon;
        if (!on) look.tint.w = 0.6f;
        char id[16];
        std::snprintf(id, sizeof(id), "tool%zu", t);
        if (tile(id, look, face, on, Reflect::enumName(tool.tool))) {
            brush.tool = on ? TerrainTool::None : tool.tool;
        }
        ImGui::SetItemTooltip("%s", terrainToolHint(tool.tool));
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    if (brush.tool == TerrainTool::None) {
        ImGui::TextWrapped("Pick a tool, then drag over the terrain in the viewport.");
    } else {
        const auto& keys = ec.state.person.prefs.keybinds;
        ImGui::TextWrapped("%s.", terrainToolHint(brush.tool));
        // The no-break space keeps the two keys on one line.
        ImGui::TextWrapped(
            "%s\xc2\xa0%s size the brush; %s puts it down.",
            keyLabel(keys.terrainBrushSmaller).buf,
            keyLabel(keys.terrainBrushLarger).buf,
            keyLabel(keys.deselect).buf
        );
    }
    ImGui::PopStyleColor();
}

void TerrainEditorPanel::drawBrush(EditorContext& ec, const TerrainAsset& terrain) {
    TerrainToolSettings& brush = ec.state.shell.terrainTool;
    sectionLabel("Brush");
    const auto [least, greatest] = brushRadii(terrain);
    propDrag(&brush.radius, {"Radius", least, greatest, 0.05f, "%.2f m"});
    propSlider(&brush.strength, {"Strength", 0.0f, 1.0f, 0.0f, "%.2f", "How fast a held brush works"});
    const char* hardnessTip = "The share of its radius it works in full";
    propSlider(&brush.hardness, {"Hardness", 0.0f, 1.0f, 0.0f, "%.2f", hardnessTip});

    // The shape that one touch of the brush leaves across its width.
    const float  width  = ImGui::GetContentRegionAvail().x;
    const float  height = EditorStyle::px(PROFILE_HEIGHT);
    const ImVec2 min    = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, height));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 max(min.x + width, min.y + height);
    dl->AddRectFilled(
        min,
        max,
        ImGui::GetColorU32(ImGuiCol_FrameBg),
        EditorStyle::px(EditorStyle::RADIUS_FIELD)
    );
    TerrainBrush::Dab dab;
    dab.radius   = 1.0f;
    dab.hardness = brush.hardness;
    ImVec2 points[PROFILE_SAMPLES + 1];
    const float pad = EditorStyle::px(EditorStyle::TIGHT);
    for (int k = 0; k <= PROFILE_SAMPLES; ++k) {
        const float across = 2.0f * static_cast<float>(k) / PROFILE_SAMPLES - 1.0f;
        const float lift   = TerrainBrush::falloff(dab, std::abs(across));
        const float x      = min.x + pad + (width - 2.0f * pad) * static_cast<float>(k) / PROFILE_SAMPLES;
        points[k] = ImVec2(x, max.y - pad - (height - 2.0f * pad) * lift);
    }
    const ImU32 line = ImGui::GetColorU32(EditorStyle::ACCENT);
    dl->AddPolyline(points, PROFILE_SAMPLES + 1, line, 0, EditorStyle::px(EditorStyle::MARK_LINE));

    if (brush.tool == TerrainTool::Flatten) {
        ImGui::Spacing();
        sectionLabel("Flatten To");
        int mode = brush.fixedHeight ? 1 : 0;
        static const char* const MODES[] = {"Where the stroke starts", "A fixed height"};
        if (propIndexCombo("Height", MODES, static_cast<int>(std::size(MODES)), &mode)) {
            brush.fixedHeight = mode == 1;
        }
        if (brush.fixedHeight) {
            const char* heightTooltip = "Above the terrain's origin";
            propDrag(&brush.height, {"Fixed Height", 0.0f, 0.0f, 0.05f, "%.2f m", heightTooltip});
        }
    }
}

void TerrainEditorPanel::drawLayers(EditorContext& ec, const TerrainAsset& terrain, Edits& edits) {
    ResourceManager&     resources = ec.frame.resources;
    TerrainToolSettings& brush     = ec.state.shell.terrainTool;
    sectionLabel("Paint Layers");

    int columns = 0;
    const float face = std::min(tileEdge(EditorStyle::px(TILE_LEAST), columns), EditorStyle::px(TILE_MOST));
    const int perRow = std::max(1, std::min<int>(columns, static_cast<int>(terrain.layers.size())));
    for (size_t l = 0; l < terrain.layers.size(); ++l) {
        if (l % static_cast<size_t>(perRow) != 0) ImGui::SameLine();
        const MaterialHandle layer = terrain.layers[l];
        const MaterialAsset* asset = resources.tryGet(layer);
        char id[32];
        std::snprintf(id, sizeof(id), "layer%zu", l);
        const std::string caption = asset ? assetShortName(asset->name()) : std::string("(empty)");
        const bool on = brush.tool == TerrainTool::Paint && brush.layer == l;
        const GpuTextureId picture = albedoPicture(ec.previews, resources, layer);
        const std::string named = asset ? asset->name() : std::string("No material");
        const std::string tip   = named + "\nClick to paint it";
        char number[24];
        std::snprintf(number, sizeof(number), "%zu", l + 1);
        const TileFace look{picture, EditorIcon::Material, albedoTint(resources, layer), number};
        if (tile(id, look, face, on, caption.c_str())) {
            brush.layer = static_cast<uint32_t>(l);
            brush.tool  = TerrainTool::Paint;
        }
        ImGui::SetItemTooltip("%s", tip.c_str());
    }

    const size_t picked = std::min<size_t>(brush.layer, terrain.layers.size() - 1);
    MaterialHandle material = terrain.layers[picked];
    float tiling = terrain.layerTiling[picked];
    const std::string label = "Layer " + std::to_string(picked + 1);
    ImGui::PushID("layer");
    const AssetSlot layerSlot{"##LayerPick", label.c_str()};
    const bool layerPicked = pickAsset<MaterialAsset>(
        layerSlot,
        resources,
        ec.previews,
        ec.state.shell.toasts,
        material
    );
    if (layerPicked) {
        edits.emplace_back([picked, material](TerrainAsset& a) {
            a.layers[picked] = material;
            a.unresolvedLayers[picked].clear();  // replaces the name that was not found
        });
    }
    const char* tileTooltip = "Meters one repeat of its maps spans";
    if (propDrag(&tiling, {"Tile Size", 0.1f, 1000.0f, 0.05f, "%.2f m", tileTooltip})) {
        edits.emplace_back([picked, tiling](TerrainAsset& a) { a.layerTiling[picked] = tiling; });
    }
    ImGui::PopID();
}

void TerrainEditorPanel::drawPlants(EditorContext& ec, const TerrainAsset& terrain, Edits& edits) {
    sectionLabel("Plants");
    drawPlantTiles(ec, terrain, edits);
    if (terrain.foliage.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Add a plant layer, give it a mesh, then paint it on.");
        ImGui::PopStyleColor();
        return;
    }
    drawPickedPlant(ec, terrain, edits);
}

void TerrainEditorPanel::drawPlantTiles(EditorContext& ec, const TerrainAsset& terrain, Edits& edits) {
    TerrainToolSettings& brush = ec.state.shell.terrainTool;
    int columns = 0;
    const float face = std::min(tileEdge(EditorStyle::px(TILE_LEAST), columns), EditorStyle::px(TILE_MOST));
    const size_t count = terrain.foliage.size();
    const size_t tiles = count + (count < TerrainAsset::MAX_FOLIAGE ? 1 : 0);
    for (size_t f = 0; f < tiles; ++f) {
        if (f % static_cast<size_t>(columns) != 0) ImGui::SameLine();
        char id[32];
        std::snprintf(id, sizeof(id), "plant%zu", f);
        const bool clicked = f == count ? addTile(id, face) : plantTile(ec, terrain.foliage[f], f, id, face);
        if (!clicked) continue;
        if (f == count) {
            // With the same seed, two layers would place their plants on the same spots.
            edits.emplace_back([](TerrainAsset& a) {
                uint32_t seed = 0;
                for (const TerrainFoliage& layer : a.foliage) seed = std::max(seed, layer.seed + 1);
                a.foliage.emplace_back().seed = seed;
            });
        }
        brush.foliage = static_cast<uint32_t>(f);
        brush.tool    = TerrainTool::Plants;
    }
}

void TerrainEditorPanel::drawPickedPlant(EditorContext& ec, const TerrainAsset& terrain, Edits& edits) {
    // The picked index can be past the last layer, after another terrain was chosen or an Add was undone.
    TerrainToolSettings& brush = ec.state.shell.terrainTool;
    const size_t count  = terrain.foliage.size();
    const size_t picked = std::min<size_t>(brush.foliage, count - 1);
    brush.foliage = static_cast<uint32_t>(picked);
    TerrainFoliage plant = settingsOf(terrain.foliage[picked]);
    if (plant.parts.empty()) plant.parts.emplace_back();

    ImGui::PushID("plant");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(("Plant " + std::to_string(picked + 1)).c_str());
    const bool remove = removeButton("removePlant", "Remove this plant layer");
    bool edited = drawPlantParts(ec, plant);
    const char* densityTooltip = "Plants a square meter where it is painted full";
    edited |= propDrag(&plant.perSquareMeter, {"Per m2", 0.0f, 100.0f, 0.01f, "%.2f", densityTooltip});
    edited |= propDrag(&plant.minScale, {"Min Scale", 0.05f, plant.maxScale, 0.01f, "%.2f"});
    edited |= propDrag(&plant.maxScale, {"Max Scale", plant.minScale, 20.0f, 0.01f, "%.2f"});
    edited |= propDrag(&plant.maxDistance, {"Draw Distance", 1.0f, 2000.0f, 0.5f, "%.0f m"});
    const char* shadowTooltip = "Grass need not; a shrub looks afloat without";
    edited |= propCheckbox("Cast Shadows", &plant.castShadows, shadowTooltip);
    ImGui::PopID();

    if (edited) {
        edits.emplace_back([picked, plant](TerrainAsset& a) {
            std::vector<uint8_t> density = std::move(a.foliage[picked].density);
            a.foliage[picked]         = plant;
            a.foliage[picked].density = std::move(density);
        });
    }
    if (remove) {
        edits.emplace_back([picked](TerrainAsset& a) {
            a.foliage.erase(a.foliage.begin() + static_cast<std::ptrdiff_t>(picked));
        });
        if (brush.foliage > 0 && brush.foliage + 1 >= count) --brush.foliage;
    }
}

bool TerrainEditorPanel::drawPlantParts(EditorContext& ec, TerrainFoliage& plant) {
    ResourceManager& resources = ec.frame.resources;
    Toasts& toasts = ec.state.shell.toasts;
    PreviewCache& previews = ec.previews;
    bool edited = false;
    int removed = -1;
    for (size_t p = 0; p < plant.parts.size(); ++p) {
        TerrainPlantPart& part = plant.parts[p];
        ImGui::PushID(static_cast<int>(p));
        if (plant.parts.size() > 1) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("Part %zu", p + 1);
            if (removeButton("removePart", "Remove this part")) removed = static_cast<int>(p);
        }
        if (pickAsset<MeshAsset>({"##PartMesh", "Mesh"}, resources, previews, toasts, part.mesh)) {
            part.unresolvedMesh.clear();
            edited = true;
        }
        const AssetSlot materialSlot{"##PartMaterial", "Material"};
        if (pickAsset<MaterialAsset>(materialSlot, resources, previews, toasts, part.material)) {
            part.unresolvedMaterial.clear();
            edited = true;
        }
        ImGui::PopID();
    }
    if (removed >= 0) {
        plant.parts.erase(plant.parts.begin() + removed);
        edited = true;
    }
    if (ImGui::Button("+  Add Part", ImVec2(-1.0f, 0.0f))) {
        plant.parts.emplace_back();
        edited = true;
    }
    return edited;
}

void TerrainEditorPanel::drawGrid(const TerrainAsset& terrain, Edits& edits) {
    sectionLabel("Grid");
    float size = terrain.size;
    const char* sizeTooltip = "Meters a side; the ground stretches with it";
    if (propDrag(&size, {"Size", 8.0f, 8192.0f, 0.5f, "%.0f m", sizeTooltip})) {
        edits.emplace_back([size](TerrainAsset& a) { a.size = size; });
    }
    // Each one splits every square of the one before into four.
    std::vector<uint32_t>    resolutions;
    std::vector<std::string> names;
    for (uint32_t r = TerrainAsset::MIN_RESOLUTION; r <= TerrainAsset::MAX_RESOLUTION; r = 2 * r - 1) {
        resolutions.push_back(r);
        names.push_back(std::to_string(r));
    }
    std::vector<const char*> labels;
    for (const std::string& n : names) labels.push_back(n.c_str());
    const auto at = std::find(resolutions.begin(), resolutions.end(), terrain.resolution);
    int pick = at == resolutions.end() ? 0 : static_cast<int>(at - resolutions.begin());
    const int count = static_cast<int>(labels.size());
    const char* resolutionTooltip = "Vertices a side; the shape, paint and plants carry over";
    if (propIndexCombo("Resolution", labels.data(), count, &pick, resolutionTooltip)) {
        const uint32_t to = resolutions[static_cast<size_t>(pick)];
        edits.emplace_back([to](TerrainAsset& a) { a.resample(to); });
    }
    ImGui::TextDisabled("Vertices %.2f m apart", terrain.spacing());
}

} // namespace Vkm::Engine

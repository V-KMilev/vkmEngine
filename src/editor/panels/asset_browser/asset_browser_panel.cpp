#include "panels/asset_browser/asset_browser_panel.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <imgui.h>
#include <glm/glm.hpp>

#include "panels/asset_browser/asset_kinds.h"
#include "system/render/editor_render_hooks.h"
#include "core/frame_context.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "resource/resource_manager.h"
#include "ui/asset/asset_drag.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"
#include "actions/create_entity.h"
#include "actions/asset_actions.h"
#include "actions/prefab_actions.h"
#include "preview/asset_pictures.h"
#include "session/asset/editor_cook.h"
#include "session/asset/file_import.h"
#include "preview/preview_cache.h"
#include "system/audio/audio_system.h"
#include "io/asset/asset_names.h"
#include "import/material_import.h"
#include "io/asset/asset_folder.h"
#include "io/project/roots.h"
#include "ui/editor_dialogs.h"
#include "asset_labels.h"
#include "view/view_placement.h"

namespace Vkm::Engine {

namespace {

std::vector<std::string> projectNames(
    AssetType type,
    const std::vector<std::string>& table,
    const std::vector<std::string>& files,
    bool walked
) {
    if (!walked) return table;
    std::vector<std::string> names;
    const std::filesystem::path folder = Roots::assets().lexically_relative(Roots::projectRoot());
    const std::string assets = folder.generic_string() + "/";
    for (const std::string& name : table) {
        const std::string file = AssetName::fileOf(name);
        const bool under = file.rfind(assets, 0) == 0;
        if (!under || std::binary_search(files.begin(), files.end(), file)) names.push_back(name);
    }
    // The extension of a file tells its kind. A model file is not an asset itself: the table lists its parts.
    for (const std::string& file : files) {
        if (AssetName::kindOf(file) == type) names.push_back(file);
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

} // namespace

const std::vector<std::string>& AssetBrowserPanel::libraryNames(EditorContext& ec, AssetType type) {
    const size_t at = static_cast<size_t>(type);
    const EditorCook& cook = *ec.state.project.cook;
    // Plus one, because 0 means never read.
    const uint64_t now = AssetFolder::project().revision() + (cook.filesRevision() << 32) + 1;
    if (m_libraryAt[at] != now) {
        m_library[at]   = projectNames(
            type,
            AssetFolder::project().namesOf(type),
            cook.files(),
            cook.filesRevision() > 0
        );
        m_libraryAt[at] = now;
    }
    return m_library[at];
}

void AssetBrowserPanel::draw(EditorContext& ec) {
    listPrefabs(ec);
    drawRail(ec);

    ImGui::BeginGroup();
    ImGui::BeginDisabled(ec.opening);
    drawToolbar(ec);
    ImGui::EndDisabled();
    ImGui::Separator();
    const bool sizing = ImGui::GetIO().KeyCtrl;
    const ImGuiWindowFlags still = sizing ? ImGuiWindowFlags_NoScrollWithMouse : ImGuiWindowFlags_None;
    if (ImGui::BeginChild("##abGrid", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, still)) {
        const float wheel = ImGui::GetIO().MouseWheel;
        if (sizing && wheel != 0.0f && ImGui::IsWindowHovered()) {
            m_cell = std::clamp(m_cell + wheel * CELL_STEP, MIN_CELL, MAX_CELL);
        }
        // While a world opens, its assets are still loading.
        if (ec.opening)  tilePlates(EditorStyle::px(m_cell));
        else if (m_kind) drawGrid(ec);
        else             drawPrefabs(ec);
    }
    ImGui::EndChild();
    ImGui::EndGroup();

    // Outside the child window, because ImGui makes a popup's id from the window that opens it.
    serviceTextureImport(ec);
    serviceSoundImport(ec);
    serviceFontImport(ec);
    serviceMaterialFolder(ec);
    drawRenameModal(ec);
    drawDeleteModal(ec);
}

void AssetBrowserPanel::drawRail(EditorContext& ec) {
    beginRail("##abRail");

    const ListedAt key{
        ec.frame.resources.revision(),
        AssetFolder::project().revision() + (ec.state.project.cook->filesRevision() << 32),
        m_filter
    };
    if (key != m_railKey) {
        std::vector<AssetRow> rows;
        for (const BrowserKind& kind : BROWSER_KINDS) {
            listRows(kind, ec.frame.resources, libraryNames(ec, kind.type), m_filter, rows);
            m_railCounts[static_cast<size_t>(kind.type)] = rows.size();
        }
        m_prefabCount = 0;
        for (const PrefabTile& prefab : m_prefabs) {
            m_prefabCount += matchesFilter(prefab.path.c_str(), m_filter);
        }
        m_railKey = key;
    }
    char count[16];
    for (const BrowserKind& kind : BROWSER_KINDS) {
        snprintf(count, sizeof(count), "%zu", m_railCounts[static_cast<size_t>(kind.type)]);
        if (railRow(assetIcon(kind.type), kind.label, m_kind == kind.type, count)) m_kind = kind.type;
    }
    // Picking the prefabs lists them again, because a file may have come or gone outside the editor.
    snprintf(count, sizeof(count), "%zu", m_prefabCount);
    if (railRow(EditorIcon::Prefab, PrefabsRow::LABEL, !m_kind, count)) {
        m_kind.reset();
        if (m_prefabsAt) (*m_prefabsAt)[1] = ~0ull;
    }

    endRail();
}

namespace {

// Goes on along the line when the next control fits in what is left of it, and on the next line when it does not.
void flowTo(float width) {
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < width) ImGui::NewLine();
}

// Why a clip cannot be heard although nothing is wrong with it. With a muted mix it even looks as if it plays.
const char* silenceOf(const Audio::Device& device) {
    if (!device.isPlaying()) return "No audio device is playing now.";
    return device.masterGain() <= 0.0f ? "The mix is muted." : nullptr;
}

} // namespace

void AssetBrowserPanel::drawToolbar(EditorContext& ec) {
    // Null for the prefabs, which have no action here and whose users are not counted.
    const BrowserKind* kind = m_kind ? kindOf(*m_kind) : nullptr;

    const float searchW = std::min(EditorStyle::px(EditorStyle::SEARCH_WIDTH), ImGui::GetContentRegionAvail().x);
    searchField("##assetFilter", m_filter, sizeof(m_filter), searchW, "Search name or folder");

    if (kind) {
        flowTo(pillSize(kind->action.label).x);
        if (ImGui::Button(kind->action.label)) runVerb(ec, *kind);
        ImGui::SetItemTooltip("%s", kind->action.hint);
        if (m_kind == AssetType::Material) {
            constexpr const char* FROM_FOLDER = "From Folder...";
            flowTo(pillSize(FROM_FOLDER).x);
            if (ImGui::Button(FROM_FOLDER)) openMaterialFolder();
            ImGui::SetItemTooltip("Build a material from a folder of maps named the usual way, and open it");
        }
        constexpr const char* UNUSED = "Unused";
        flowTo(pillSize(UNUSED).x);
        toggleChip(UNUSED, &m_unusedOnly, EditorStyle::ACCENT);
        ImGui::SetItemTooltip("Only what nothing in this scene uses");
    }

    const float glyph   = ImGui::GetTextLineHeight();
    const float gap     = EditorStyle::px(EditorStyle::TIGHT);
    const char* silence = m_kind == AssetType::AudioClip ? silenceOf(ec.audioSystem.device()) : nullptr;
    if (silence) {
        flowTo(glyph + gap + ImGui::CalcTextSize(silence).x);
        cardNote(Note::Warning, "%s", silence);
    }

    const float sizeWidth = EditorStyle::px(SIZE_SLIDER);
    const float whole     = glyph + gap + sizeWidth;
    flowTo(whole);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - whole));
    const ImVec2 at  = ImGui::GetCursorScreenPos();
    const float  row = ImGui::GetFrameHeight();
    ImGui::Dummy(ImVec2(glyph, row));
    const ImVec2 center(at.x + glyph * 0.5f, at.y + row * 0.5f);
    const ImU32 ink = ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY);
    drawEditorIcon(ImGui::GetWindowDrawList(), EditorIcon::Texture, center, glyph * 0.40f, ink);
    ImGui::SameLine(0.0f, gap);
    trackSlider("##tileSize", &m_cell, MIN_CELL, MAX_CELL, sizeWidth);
    ImGui::SetItemTooltip("Tile size; Ctrl+wheel over the tiles too");
}

void AssetBrowserPanel::runVerb(EditorContext& ec, const BrowserKind& kind) {
    switch (kind.action.verb) {
        case BrowserKind::Verb::NewMaterial:
            if (MaterialHandle h = EditorActions::createNewMaterial(ec.frame.resources, ec.state)) {
                ec.state.shell.openAssetEditor(AssetType::Material, h.key);
            }
            break;
        case BrowserKind::Verb::NewTerrain:
            EditorActions::createEntity(ec, EditorActions::EntityKind::Terrain);
            break;
        case BrowserKind::Verb::ImportModel:   ec.state.shell.requests.post(Request::ImportModel); break;
        case BrowserKind::Verb::ImportTexture: openTextureImport(); break;
        case BrowserKind::Verb::ImportSound:   openSoundImport();   break;
        case BrowserKind::Verb::ImportFont:    openFontImport();    break;
    }
}

void AssetBrowserPanel::drawGrid(EditorContext& ec) {
    const BrowserKind* kind = m_kind ? kindOf(*m_kind) : nullptr;
    if (!kind) return;
    const std::vector<std::string>& library = libraryNames(ec, kind->type);
    const uint64_t libraryAt = m_libraryAt[static_cast<size_t>(kind->type)];
    const GridView view{library, libraryAt, m_filter, m_unusedOnly, EditorStyle::px(m_cell)};
    if (m_grid.draw(ec, *kind, view, m_modals)) runVerb(ec, *kind);
}

void AssetBrowserPanel::listPrefabs(EditorContext& ec) {
    const ResourceManager& resources = ec.frame.resources;
    const std::array<uint64_t, 2> at = {resources.epoch(), ec.state.document.commands.revision()};
    if (m_prefabsAt == at || (m_prefabsAt && ec.state.document.commands.mergeTarget())) return;
    // A prefab whose file has not changed keeps its figure, as long as the same set of assets is loaded.
    const bool sameGraph = m_prefabsAt && (*m_prefabsAt)[0] == at[0];
    m_prefabsAt = at;

    std::vector<PrefabTile> listed;
    for (const std::string& path : EditorActions::listPrefabs()) {
        PrefabTile prefab;
        std::error_code error;
        prefab.path    = path;
        prefab.caption = std::filesystem::path(path).stem().string();
        prefab.written = std::filesystem::last_write_time(Roots::resolveProjectPath(path), error);
        const auto was = std::find_if(m_prefabs.begin(), m_prefabs.end(), [&](const PrefabTile& old) {
            return old.path == path;
        });
        if (sameGraph && was != m_prefabs.end() && was->written == prefab.written) {
            prefab.figure  = std::move(was->figure);
            prefab.figured = was->figured;
        }
        listed.push_back(std::move(prefab));
    }
    m_prefabs = std::move(listed);
    m_railKey = ListedAt{};
}

void AssetBrowserPanel::drawPrefabs(EditorContext& ec) {
    if (m_prefabs.empty()) {
        emptyStateHeading(EditorIcon::Prefab, PrefabsRow::EMPTY_TITLE, PrefabsRow::EMPTY_DETAIL, 0);
        return;
    }
    m_shown.clear();
    for (size_t i = 0; i < m_prefabs.size(); ++i) {
        if (matchesFilter(m_prefabs[i].path.c_str(), m_filter)) m_shown.push_back(i);
    }
    if (m_shown.empty()) {
        ImGui::TextDisabled("Nothing matches the search.");
        return;
    }

    // Tiles that are off the screen build and draw nothing.
    const float face = EditorStyle::px(m_cell);
    bool built = false;
    tileGrid(static_cast<int>(m_shown.size()), face, [&](int i) {
        built = drawPrefabTile(ec, m_prefabs[m_shown[static_cast<size_t>(i)]], face, !built) || built;
    });
}

bool AssetBrowserPanel::drawPrefabTile(EditorContext& ec, PrefabTile& prefab, float face, bool mayBuild) {
    // The figure is made by building the prefab in a scene of its own, at most one in a frame.
    ResourceManager& resources = ec.frame.resources;
    const bool stands = figureStands(resources, prefab.figure);
    const bool builds = mayBuild && !(prefab.figured && stands);
    if (builds) {
        prefab.figure  = prefabFigure(resources, prefab.path);
        prefab.figured = true;
    }
    TileFace look;
    look.glyph = EditorIcon::Prefab;
    // A figure that has lost an asset refers to something that does not exist.
    if (prefab.figured && (builds || stands)) {
        look.picture = prefabPicture(ec.previews, resources, prefab.path, prefab.figure);
    }
    // Faint while the picture is still to come. A prefab without meshes never gets one.
    const bool none = prefab.figured && prefab.figure.empty();
    if (!look.picture && !none) look.tint.w = FAINT_GLYPH;

    ImGui::PushID(prefab.path.c_str());
    ImGui::BeginGroup();
    tile("tile", look, face, false);
    const bool faceHovered = ImGui::IsItemHovered();
    if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload(PREFAB_DRAG, prefab.path.c_str(), prefab.path.size() + 1);
        ImGui::TextUnformatted(prefab.caption.c_str());
        ImGui::EndDragDropSource();
    }
    ImGui::SetItemTooltip("%s\nDrag it into the view, or double-click, to place one", prefab.path.c_str());
    if (faceHovered && !ec.input.playing && renameKeyPressed()) m_modals.openRename({}, {}, prefab.path);
    if (ImGui::BeginPopupContextItem("##tilectx")) {
        drawPrefabMenu(ec, prefab.path);
        ImGui::EndPopup();
    }
    if (faceHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        const ViewAim&  aim = ec.state.shell.viewAim;
        const glm::vec3 at  = ViewPlacement::placeInView(ec.world(), ec.frame.resources, aim, 0.0f);
        EditorActions::placePrefab(ec, prefab.path, at);
    }
    clippedLine(prefab.caption.c_str(), face, false);
    ImGui::EndGroup();
    ImGui::PopID();
    return builds;
}

void AssetBrowserPanel::drawPrefabMenu(EditorContext& ec, const std::string& path) {
    const bool named = EditorActions::isPrefabUsed(ec.world(), path);
    const char* used = named ? "(in use - the scene places or names it)" : nullptr;
    sectionLabel(path.c_str());
    ImGui::Separator();
    m_modals.drawItems({}, {}, path, ec.input.playing, used);
}

void AssetBrowserPanel::openTextureImport() {
    FilePicker::Options options;
    options.title      = "Import Texture";
    options.root       = Roots::assets();
    options.recursive  = true;
    options.extensions.assign(IMAGE_EXTENSIONS.begin(), IMAGE_EXTENSIONS.end());
    options.hint       = "PNG / JPG / TGA / BMP, read as color (sRGB); Ctrl or Shift picks several";
    options.many       = true;
    options.bringsIn   = true;
    m_texturePicker.open(options);
}

void AssetBrowserPanel::serviceTextureImport(EditorContext& ec) {
    std::vector<std::string> picked;
    if (!m_texturePicker.draw(picked)) return;

    FileImport::importFiles(picked, ec.state);
}

void AssetBrowserPanel::openSoundImport() {
    FilePicker::Options options;
    options.title      = "Import Sound";
    options.root       = Roots::assets();
    options.recursive  = true;
    options.extensions.assign(AUDIO_EXTENSIONS.begin(), AUDIO_EXTENSIONS.end());
    options.hint       = "WAV / MP3 / FLAC; Ctrl or Shift picks several";
    options.many       = true;
    options.bringsIn   = true;
    m_soundPicker.open(options);
}

void AssetBrowserPanel::serviceSoundImport(EditorContext& ec) {
    std::vector<std::string> picked;
    if (!m_soundPicker.draw(picked)) return;

    FileImport::importFiles(picked, ec.state);
}

void AssetBrowserPanel::openFontImport() {
    FilePicker::Options options;
    options.title      = "Import Font";
    options.root       = Roots::assets();
    options.recursive  = true;
    options.extensions.assign(FONT_EXTENSIONS.begin(), FONT_EXTENSIONS.end());
    options.hint       = "TTF / OTF; Ctrl or Shift picks several";
    options.many       = true;
    options.bringsIn   = true;
    m_fontPicker.open(options);
}

void AssetBrowserPanel::serviceFontImport(EditorContext& ec) {
    std::vector<std::string> picked;
    if (!m_fontPicker.draw(picked)) return;

    FileImport::importFiles(picked, ec.state);
}

void AssetBrowserPanel::openMaterialFolder() {
    FilePicker::Options options;
    options.title = "Material From Folder";
    options.root  = Roots::assets();
    options.kind  = FilePicker::Kind::Directories;
    m_folderPicker.open(options);
}

void AssetBrowserPanel::serviceMaterialFolder(EditorContext& ec) {
    std::string folder;
    if (!m_folderPicker.draw(folder)) return;

    const MaterialHandle built = loadMaterialFromFolder(folder, ec.frame.resources);
    if (!built) {
        ec.state.shell.toasts.push(ToastKind::Error, "Could not build a material from " + folder + ": the Console says why");
        return;
    }
    ec.state.shell.openAssetEditor(AssetType::Material, built.key);
}

void AssetBrowserPanel::drawRenameModal(EditorContext& ec) {
    // A plain name keeps the file in its folder. A path from the project's root moves it.
    AssetTarget& rename = m_modals.rename;
    char* text = m_modals.renameText;
    const bool renamed = renameDialog("Rename File", rename.open, text, sizeof(m_modals.renameText));
    if (renamed && !rename.kind)    EditorActions::renamePrefab(ec, rename.name, text);
    else if (renamed && rename.key) EditorActions::renameAsset(ec, *rename.kind, rename.key, text);
    if (!rename.open) rename.key = {};
}

void AssetBrowserPanel::drawDeleteModal(EditorContext& ec) {
    AssetTarget& deletion = m_modals.deletion;
    if (!beginDialog("Delete File", deletion.open)) return;

    const std::string file = AssetName::fileOf(deletion.name);
    ImGui::Text("Delete the file '%s'?", file.c_str());
    if (deletion.kind) ImGui::TextDisabled("Every asset of it goes with it.");
    ImGui::TextDisabled("Undo cannot bring it back. Refused while a file of the project names it.");

    // The undo step that removed its last use still refers to it, so the history is dropped too.
    const size_t depth = ec.state.document.commands.undoDepth() + ec.state.document.commands.redoDepth();
    if (depth > 0) {
        ImGui::TextDisabled(
            "The undo history goes with it (%zu step%s), because a step can still name the file.",
            depth,
            depth == 1 ? "" : "s"
        );
    }

    DialogChoice choice{"Delete"};
    choice.destructive = true;
    const DialogResult r = dialogButtons(deletion.open, choice);
    const bool confirmed = r == DialogResult::Confirm;
    if (confirmed && !deletion.kind) EditorActions::deletePrefab(ec, deletion.name);
    const bool deleted = confirmed && deletion.kind && deletion.key
        && EditorActions::deleteAsset(ec, *deletion.kind, deletion.key);
    // The picture is kept under the asset's slot, which the next asset of the kind may take.
    if (deleted) {
        ec.previews.evict(PreviewCache::thumbnailKey(*deletion.kind, deletion.key.index));
    }
    if (r != DialogResult::None) deletion.key = {};
    endDialog();
}

} // namespace Vkm::Engine

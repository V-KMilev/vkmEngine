#include "panels/asset_browser/asset_tile.h"

#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "actions/asset_actions.h"
#include "actions/asset_use.h"
#include "actions/asset_users.h"
#include "actions/create_entity.h"
#include "asset_editors/asset_editors.h"
#include "asset_labels.h"
#include "audition.h"
#include "core/frame_context.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/scene.h"
#include "editor_state.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "preview/asset_pictures.h"
#include "preview/preview_cache.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"
#include "system/audio/audio_system.h"
#include "ui/asset/asset_drag.h"
#include "ui/audition_transport.h"
#include "ui/editor_context.h"
#include "ui/editor_keys.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

constexpr float TRANSPORT_INSET = 5.0f;  ///< Between the play buttons of a sound and the corner of its tile, in design pixels.

const char* tileProblem(const ResourceManager& resources, AssetType type, const AssetRow& row) {
    if (!row.loaded) return "not loaded";
    if (type == AssetType::AnimationClip) {
        const AnimationClipAsset& clip = resources.get(AnimationClipHandle{row.key});
        if (!resources.findByName<SkeletonAsset>(clip.skeleton)) return "no rig";
    }
    return nullptr;
}

const char* shownName(const AssetRow& row) {
    return row.name.empty() ? "(unnamed)" : row.name.c_str();
}

bool opensWindow(AssetType type) {
    return AssetEditors::opens(type) || type == AssetType::Terrain;
}

// One that fails is not tried again until the mouse button is released.
StorageIndex loadedKey(TileFrame& frame, const BrowserKind& kind, const AssetRow& row) {
    if (row.loaded) return row.key;
    if (row.name == frame.unloadable) return {};
    EditorContext& ec    = frame.context.ec;
    const bool     loads = static_cast<bool>(loadAsset(kind.type, row.name, ec.frame.resources));
    if (!loads) ec.state.shell.toasts.push(ToastKind::Error, "Could not load " + row.name);
    const StorageIndex key = loads ? kind.find(ec.frame.resources, row.name) : StorageIndex{};
    if (!key) frame.unloadable = row.name;
    return key;
}

void openAsset(EditorContext& ec, AssetType type, StorageIndex key) {
    EditorState& state = ec.state;
    if (type != AssetType::Terrain) {
        state.shell.openAssetEditor(type, key);
        return;
    }
    EntityId placing{};
    ec.world().forEach<Terrain>([&](EntityId id, const Terrain& terrain) {
        if (!placing && terrain.terrain == TerrainHandle{key}) placing = id;
    });
    // No entity in the scene uses this terrain, so place one.
    if (!placing) placing = EditorActions::placeAsset(ec, type, key, state.shell.viewAim);
    if (!placing) return;
    state.document.selection.select(placing);
    openTerrain(state, placing);
}

void selectUsers(EditorContext& ec, const BrowserKind& kind, const AssetRow& row) {
    const Scene& scene = ec.world();
    const std::vector<EntityId> users = AssetUse::usersOf(kind.type, row.key, scene, ec.frame.resources);
    if (users.empty()) {
        ec.state.shell.toasts.push(ToastKind::Info, "No entity uses " + row.name + ": the sky or another asset does");
        return;
    }
    ec.state.document.selection.clear();
    for (const EntityId id : users) ec.state.document.selection.add(id);
}

GpuTextureId tilePicture(const TileFrame& frame, const BrowserKind& kind, const AssetRow& row) {
    EditorContext& ec = frame.context.ec;
    ResourceManager& resources = ec.frame.resources;
    GpuTextureId picture = 0;
    if (row.loaded && picturePlays(kind.type) && row.key == frame.playing) {
        picture = playingPicture(ec.previews, resources, kind.type, row.key, frame.playedFor);
    }
    if (!picture && row.loaded) {
        picture = assetPicture(ec.previews, resources, kind.type, row.key, row.version);
    } else if (!picture) {
        picture = ec.previews.libraryPicture(row.picture, kind.type, row.name);
    }
    return picture;
}

void drawTileTooltip(EditorContext& ec, const BrowserKind& kind, const AssetRow& row, bool orphan) {
    const char* name = shownName(row);
    if (!row.loaded) {
        itemTip("%s\nIn the project, not loaded: using it loads it", name);
        return;
    }
    const DetailText full = kind.detail(ec.frame.resources, row.key);
    const char* problem   = tileProblem(ec.frame.resources, kind.type, row);
    itemTip(
        "%s\n%s%s%s%s",
        name,
        full.buf,
        problem ? "\n" : "",
        problem ? problem : "",
        orphan ? "\nNothing in this scene uses it" : ""
    );
}

bool drawTileFace(TileFrame& frame, const BrowserKind& kind, const AssetRow& row, bool orphan) {
    EditorContext& ec = frame.context.ec;
    // Faint while the picture is still to come. An asset with no kept picture on the disk gets none until it is loaded.
    TileFace look;
    look.picture = tilePicture(frame, kind, row);
    look.glyph   = assetIcon(kind.type);
    look.badge   = row.loaded && kind.badge ? kind.badge(frame.context, row.key) : nullptr;
    if (!look.picture && (row.loaded || ec.previews.coming(row.picture))) look.tint.w = FAINT_GLYPH;
    tile("tile", look, frame.face, false);
    const bool hovered = ImGui::IsItemHovered();
    if (hovered && row.loaded && picturePlays(kind.type)) frame.pointed = row.key;
    if (ImGui::BeginDragDropSource()) {
        if (const StorageIndex key = loadedKey(frame, kind, row)) {
            const AssetDrag drag{kind.type, key};
            ImGui::SetDragDropPayload(ASSET_DRAG, &drag, sizeof(drag));
        }
        ImGui::TextUnformatted(shownName(row));
        ImGui::EndDragDropSource();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        drawTileTooltip(ec, kind, row, orphan);
        // The Delete key is not used here, because it would delete the selected entity too.
        const bool renames = row.loaded && !ec.input.playing && renameKeyPressed();
        if (renames) frame.modals.openRename(kind.type, row.key, row.name);
    }
    return hovered;
}

void drawLoadedItems(TileFrame& frame, const BrowserKind& kind, const AssetRow& row, bool orphan) {
    EditorContext& ec = frame.context.ec;
    ImGui::Separator();
    const char* used = orphan ? nullptr : "(in use - clear the references first)";
    frame.modals.drawItems(kind.type, row.key, row.name, ec.input.playing, used);
    // When there are none, the sky or another asset uses it.
    if (!orphan && ImGui::MenuItem("Select Users")) selectUsers(ec, kind, row);
}

void drawTileMenu(TileFrame& frame, const BrowserKind& kind, const AssetRow& row, bool orphan) {
    EditorContext& ec = frame.context.ec;
    sectionLabel(shownName(row));
    ImGui::Separator();
    if (!row.loaded && ImGui::MenuItem("Load")) loadedKey(frame, kind, row);
    if (opensWindow(kind.type) && ImGui::MenuItem("Open")) {
        if (const StorageIndex key = loadedKey(frame, kind, row)) openAsset(ec, kind.type, key);
    }
    if (kind.assign.label) {
        const Scene& scene   = ec.world();
        const EntityId sel   = ec.state.document.selection.active();
        const bool canAssign = sel && scene.isAlive(sel) && EditorActions::assignsTo(kind.type, scene, sel);
        ImGui::BeginDisabled(!canAssign);
        if (ImGui::MenuItem(kind.assign.label)) {
            if (const StorageIndex key = loadedKey(frame, kind, row)) {
                EditorActions::assignAsset(ec, sel, kind.type, key);
            }
        }
        ImGui::EndDisabled();
        if (!canAssign) ImGui::TextDisabled("%s", kind.assign.hint);
    }
    if (row.loaded) drawLoadedItems(frame, kind, row, orphan);
}

void drawTileSound(
    const TileFrame& frame,
    const BrowserKind& kind,
    const AssetRow& row,
    const ImVec2& faceMin
) {
    if (kind.type != AssetType::AudioClip || !row.loaded) return;
    EditorContext& ec = frame.context.ec;
    // With its generation, or a clip in a slot that was used again would show the buttons of the old one.
    const AuditionOwner owner{AudioClipHandle{row.key}, {}};
    const Audition& audition = ec.state.document.audition;
    Audio::Device& device    = ec.audioSystem.device();
    const ImVec2        faceMax(faceMin.x + frame.face, faceMin.y + frame.face);
    const bool heard   = audition.owner == owner && device.isVoiceActive(audition.voice);
    const bool pointed = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(faceMin, faceMax);
    if (!pointed && !heard) return;

    const float  ih   = ImGui::GetFrameHeight();
    const float  pad  = EditorStyle::px(TRANSPORT_INSET);
    const ImVec2 back = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(faceMin.x + pad, faceMax.y - ih - pad));
    const AudioClipAsset& clip = ec.frame.resources.get(owner.clip);
    const AuditionSource played{owner, &clip};
    auditionTransport("abSnd", device, ec.state.document.audition, played, ih);
    if (heard) {
        ImGui::SameLine(0.0f, EditorStyle::px(EditorStyle::TIGHT));
        const float left = faceMax.x - pad - ImGui::GetCursorScreenPos().x;
        auditionScrubber("abPos", device, audition, played, left);
    }
    ImGui::SetCursorScreenPos(back);
}

void drawTileCaption(const TileFrame& frame, const BrowserKind& kind, const AssetRow& row) {
    // Dim while the asset is not loaded, and in the warning color while something keeps the asset from working.
    const std::string caption = assetCaption(row.name);
    if (row.loaded && tileProblem(frame.context.ec.frame.resources, kind.type, row)) {
        ImGui::TextColored(EditorStyle::WARNING, "%s", elidedLine(caption.c_str(), frame.face).c_str());
    } else {
        clippedLine(caption.c_str(), frame.face, !row.loaded);
    }
    itemTip("%s", shownName(row));
}

} // namespace

void FileModals::openRename(std::optional<AssetType> kind, StorageIndex key, const std::string& name) {
    const std::string file = AssetName::fileOf(name);
    snprintf(renameText, sizeof(renameText), "%s", file.c_str());
    rename = AssetTarget{kind, key, file, true};
}

void FileModals::drawItems(
    std::optional<AssetType> kind,
    StorageIndex key,
    const std::string& name,
    bool playing,
    const char* used
) {
    // Stop brings back a world and an undo history that hold the file's name.
    ImGui::BeginDisabled(playing);
    if (ImGui::MenuItem("Rename File...")) openRename(kind, key, name);
    ImGui::BeginDisabled(used != nullptr);
    if (ImGui::MenuItem("Delete File...")) deletion = AssetTarget{kind, key, name, true};
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    const char* why = playing ? "(stop the session first)" : used;
    if (why) ImGui::TextDisabled("%s", why);
}

bool renameKeyPressed() {
    return ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(RENAME_KEY);
}

void drawAssetTile(TileFrame& frame, const BrowserKind& kind, const AssetRow& row) {
    EditorContext& ec     = frame.context.ec;
    const bool     orphan = row.loaded && !ec.assetUsers.of(ec, kind.type).isUsed(row.key.index);

    // From the name, so that the id stays the same when the asset is loaded during a drag.
    if (row.name.empty()) ImGui::PushID(static_cast<int>(row.key.index));
    else                  ImGui::PushID(row.name.c_str());
    ImGui::BeginGroup();

    const ImVec2 faceMin = ImGui::GetCursorScreenPos();
    const bool   hovered = drawTileFace(frame, kind, row, orphan);
    if (ImGui::BeginPopupContextItem("##tilectx")) {
        drawTileMenu(frame, kind, row, orphan);
        ImGui::EndPopup();
    }
    drawTileSound(frame, kind, row, faceMin);

    // A double-click on an asset of a kind that has no window only loads it.
    const bool opens   = opensWindow(kind.type);
    const bool doubled = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (doubled && (opens || !row.loaded)) {
        const StorageIndex key = loadedKey(frame, kind, row);
        if (key && opens) openAsset(ec, kind.type, key);
    }

    drawTileCaption(frame, kind, row);
    ImGui::EndGroup();
    ImGui::PopID();
}

} // namespace Vkm::Engine

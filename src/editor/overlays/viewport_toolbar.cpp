#include "overlays/viewport_toolbar.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <iterator>

#include <imgui.h>

#include "actions/editor_commands.h"
#include "ecs/scene.h"
#include "core/host_chrome.h"
#include "core/frame_context.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/render/camera.h"
#include "editor_state.h"
#include "ui/editor_keys.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/editor_context.h"
#include "core/render_mode.h"
#include "ui/style/editor_tips.h"
#include "view/camera_controller_system.h"
#include "entity_labels.h"
#include "overlays/gizmo/shown_kinds.h"
#include "overlays/overlay_strip.h"

namespace Vkm::Engine {

namespace {

using C = EditorCommand;

constexpr float VIEW_BAR_BUTTONS = 5.0f;  ///< Shading, the view's camera, Show, the projection and Frame.

void tipFor(char* buf, size_t n, const char* name, const KeyBind& bind) {
    snprintf(buf, n, "%s  (%s)", name, keyLabel(bind).buf);
}

void commandButton(
    EditorContext& ec,
    const char* id,
    EditorIcon icon,
    const char* tip,
    EditorCommand command
) {
    ImGui::BeginDisabled(!canRun(ec, command));
    if (iconButton(id, icon, tip, OverlayStrip::button())) runCommand(ec, command);
    ImGui::EndDisabled();
}

void viewRows(EditorContext& ec) {
    CameraControllerSystem& camera = ec.cameraController;
    const Scene& scene = ec.world();
    const EntityId main = ec.frame.camera.of(scene);
    if (ImGui::MenuItem("Editor", nullptr, !camera.lookingThrough())) camera.lookThrough({});
    scene.forEach<Camera, Transform>([&](EntityId id, const Camera&, const Transform&) {
        char label[80];
        snprintf(label, sizeof(label), id == main ? "%s  (main)" : "%s", entityName(scene, id).buf);
        ImGui::PushID(static_cast<int>(id.slot()));
        if (ImGui::MenuItem(label, nullptr, camera.lookingThrough() == id)) camera.lookThrough(id);
        ImGui::PopID();
    });
}

// `away` says that the list is not at its usual choice.
bool listButton(const char* id, EditorIcon icon, bool away, const char* tip) {
    const float  side    = OverlayStrip::button();
    const bool   pressed = iconButton(id, icon, tip, side, away ? &EditorStyle::ACCENT : nullptr);
    const ImVec2 min     = ImGui::GetItemRectMin();
    const ImVec2 corner(min.x + side * 0.92f, min.y + side * 0.86f);
    const ImU32 ink = ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY);
    drawEditorIcon(ImGui::GetWindowDrawList(), EditorIcon::ChevronDown, corner, side * 0.1f, ink);
    return pressed;
}

bool beginColumnPopup(const char* id) {
    const ImVec2 at(ImGui::GetWindowPos().x - OverlayStrip::gap(), ImGui::GetItemRectMin().y);
    ImGui::SetNextWindowPos(at, ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
    return ImGui::BeginPopup(id);
}

void drawViewList(EditorContext& ec) {
    const CameraControllerSystem& camera = ec.cameraController;
    const EntityId through = camera.lookingThrough();
    const EntityName name = through ? entityName(ec.world(), through) : EntityName{"Editor"};
    char tip[128];
    snprintf(
        tip,
        sizeof(tip),
        "View: %s. Look through the editor's view, or preview a scene camera",
        name.buf
    );
    if (listButton("view", EditorIcon::Camera, static_cast<bool>(through), tip)) {
        ImGui::OpenPopup("##ViewList");
    }
    if (beginColumnPopup("##ViewList")) {
        viewRows(ec);
        ImGui::EndPopup();
    }
}

} // namespace

const char* ViewportToolbar::hint(EditorTool tool) {
    switch (tool) {
        case EditorTool::Select:    return "Select: click picks; Shift adds, Ctrl toggles";
        case EditorTool::Translate: return "Move: drag a handle; Ctrl snaps, Alt copies";
        case EditorTool::Rotate:    return "Rotate: drag a ring; Ctrl snaps, Alt copies";
        case EditorTool::Scale:     return "Scale: drag a handle; Ctrl snaps, Alt copies";
        case EditorTool::Count:     break;
    }
    return "";
}

float ViewportToolbar::viewBarBottom() {
    // The border lies inside the padding.
    return OverlayStrip::inset() + OverlayStrip::button() * VIEW_BAR_BUTTONS
        + OverlayStrip::gap() * (VIEW_BAR_BUTTONS - 1) + OverlayStrip::pad() * 2.0f;
}

void ViewportToolbar::showRows(EditorContext& ec) {
    EditorState& state = ec.state;
    ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
    HostChrome::Display& grid = state.project.display;
    const struct {
        const char* label;
        bool*       shown;
    } axes[] = {{"X Axis", &grid.gridAxisX}, {"Y Axis", &grid.gridAxisY}, {"Z Axis", &grid.gridAxisZ}};
    ImGui::SeparatorText("Grid");
    itemTip(
        "%s hides the whole grid, and again brings back the axes it hid",
        keyLabel(state.person.prefs.keybinds.toggleGrid).buf
    );
    for (const auto& axis : axes) {
        ImGui::MenuItem(axis.label, nullptr, axis.shown);
        itemTip("An axis on draws its line; two on, their plane: X and Z the ground");
    }
    ImGui::SeparatorText("Markers and Shapes");
    GizmoVisibility& gizmos = state.project.gizmos;
    const bool gameHasView  = ec.input.gameHasViewport();
    const auto shown = [&](const ShownKind& kind) { return shows(gizmos, kind.category, gameHasView); };
    const bool all = std::all_of(std::begin(SHOWN_KINDS), std::end(SHOWN_KINDS), shown);
    if (ImGui::MenuItem("All", nullptr, all)) {
        for (const ShownKind& kind : SHOWN_KINDS) {
            if (shown(kind) == all) toggle(gizmos, kind.category, gameHasView);
        }
    }
    for (const ShownKind& kind : SHOWN_KINDS) {
        if (kind.startsGroup) ImGui::Separator();
        if (ImGui::MenuItem(kind.label, nullptr, shown(kind))) toggle(gizmos, kind.category, gameHasView);
    }
    ImGui::PopItemFlag();
}

void ViewportToolbar::shadingRows(RenderMode& mode) {
    using Modes = Reflect::EnumNames<RenderMode>;
    for (size_t i = 0; i < Modes::count; ++i) {
        const RenderMode row = static_cast<RenderMode>(i);
        if (ImGui::MenuItem(Modes::values[i], nullptr, row == mode)) mode = row;
    }
}

void ViewportToolbar::drawViewBar(EditorContext& ec) {
    if (ec.input.gameHasViewport()) {
        m_viewBarHovered = false;
        return;
    }
    EditorState& state = ec.state;
    CameraControllerSystem& camera = ec.cameraController;
    const auto& kb = state.person.prefs.keybinds;

    if (OverlayStrip::beginColumn("##ViewportViewBar", OverlayStrip::Edge::Right)) {
        using Modes = Reflect::EnumNames<RenderMode>;
        RenderMode& mode = state.project.display.mode;
        char modeTip[96];
        snprintf(modeTip, sizeof(modeTip), "Shading: %s", Modes::values[static_cast<size_t>(mode)]);
        if (listButton("mode", EditorIcon::Material, mode != RenderMode::Lit, modeTip)) {
            ImGui::OpenPopup("##ModeList");
        }
        if (beginColumnPopup("##ModeList")) {
            shadingRows(mode);
            ImGui::EndPopup();
        }

        drawViewList(ec);

        const char* showTip = "What the view shows: the grid, and the markers and shapes in the world";
        if (iconButton("show", EditorIcon::Eye, showTip, OverlayStrip::button())) ImGui::OpenPopup("##Show");
        if (beginColumnPopup("##Show")) {
            showRows(ec);
            ImGui::EndPopup();
        }

        const bool  ortho    = camera.isOrthographic();
        const char* projName = ortho ? "Orthographic (to perspective)" : "Perspective (to orthographic)";
        char projTip[128];
        char frameTip[128];
        tipFor(projTip, sizeof(projTip), projName, kb.toggleOrthographic);
        tipFor(
            frameTip,
            sizeof(frameTip),
            "Frame the selection, or everything when nothing is selected",
            kb.frame
        );
        const EditorIcon projIcon = ortho ? EditorIcon::Orthographic : EditorIcon::Perspective;
        commandButton(ec, "proj", projIcon, projTip, C::ToggleOrthographic);
        commandButton(ec, "frame", EditorIcon::Frame, frameTip, C::Frame);

        m_viewBarHovered = ImGui::IsWindowHovered(
            ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem
        );
    } else {
        m_viewBarHovered = false;
    }
    OverlayStrip::end();
}

namespace {

// The steps that the menu of the snap button offers.
constexpr float MOVE_STEPS[]   = {0.05f, 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f};       ///< In meters.
constexpr float ROTATE_STEPS[] = {5.0f, 10.0f, 15.0f, 22.5f, 30.0f, 45.0f, 90.0f};  ///< In degrees.
constexpr float SCALE_STEPS[]  = {0.05f, 0.1f, 0.25f, 0.5f, 1.0f};                  ///< 1 is the model's own size.

template <size_t N>
void stepRow(const char* heading, const char* unit, const float (&steps)[N], float& step) {
    ImGui::SeparatorText(heading);
    for (const float choice : steps) {
        char label[24];
        snprintf(label, sizeof(label), "%g%s", choice, unit);
        if (ImGui::MenuItem(label, nullptr, step == choice)) step = choice;
    }
}

} // namespace

void ViewportToolbar::drawSnapSteps(Preferences& prefs) {
    if (!ImGui::BeginPopup("##SnapSteps")) return;
    stepRow("Move", " m", MOVE_STEPS, prefs.snapTranslate);
    stepRow("Rotate", " deg", ROTATE_STEPS, prefs.snapRotate);
    stepRow("Scale", "", SCALE_STEPS, prefs.snapScale);
    ImGui::EndPopup();
}

void ViewportToolbar::draw(EditorContext& ec) {
    if (ec.input.gameHasViewport()) {
        m_hovered = false;
        return;
    }
    EditorState& state = ec.state;
    const auto&  kb    = state.person.prefs.keybinds;

    auto tool = [&](
        const char* id,
        EditorIcon icon,
        EditorTool which,
        const char* name,
        EditorCommand command
    ) {
        char tip[128];
        tipFor(tip, sizeof(tip), name, kb.*keyOf(command));
        const bool on = state.person.tool == which;
        if (iconChoice(id, icon, on, tip, OverlayStrip::button())) runCommand(ec, command);
    };

    if (OverlayStrip::beginColumn("##ViewportTools", OverlayStrip::Edge::Left)) {
        tool("sel", EditorIcon::Select, EditorTool::Select,    "Select", C::GizmoSelect);
        tool("mov", EditorIcon::Move,   EditorTool::Translate, "Move",   C::GizmoTranslate);
        tool("rot", EditorIcon::Rotate, EditorTool::Rotate,    "Rotate", C::GizmoRotate);
        tool("scl", EditorIcon::Scale,  EditorTool::Scale,     "Scale",  C::GizmoScale);

        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - OverlayStrip::gap() + OverlayStrip::groupGap());
        const bool world = state.person.gizmoMode == GizmoMode::World;
        char spcTip[128];
        const char* space = world ? "Space: World, but Scale stays Local" : "Space: Local";
        tipFor(spcTip, sizeof(spcTip), space, kb.gizmoToggleSpace);
        const EditorIcon spcIcon = world ? EditorIcon::SpaceWorld : EditorIcon::SpaceLocal;
        commandButton(ec, "spc", spcIcon, spcTip, C::GizmoToggleSpace);
        Preferences& prefs = state.person.prefs;
        char snapTip[160];
        snprintf(
            snapTip,
            sizeof(snapTip),
            "Grid snap: %g m, %g deg, %g (hold Ctrl for temporary; right-click for the steps)",
            prefs.snapTranslate,
            prefs.snapRotate,
            prefs.snapScale
        );
        if (iconToggle("snp", EditorIcon::Snap, prefs.snapEnabled, snapTip, OverlayStrip::button()))
            prefs.snapEnabled = !prefs.snapEnabled;
        ImGui::OpenPopupOnItemClick("##SnapSteps", ImGuiPopupFlags_MouseButtonRight);
        drawSnapSteps(prefs);

        m_hovered = ImGui::IsWindowHovered(
            ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem
        );
    } else {
        m_hovered = false;
    }
    OverlayStrip::end();
}

} // namespace Vkm::Engine

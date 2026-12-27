#include "chrome/editor_menu_bar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include <imgui.h>

#include "ui/create_menu.h"
#include "actions/editor_commands.h"
#include "chrome/dock_layout.h"
#include "chrome/playback_bar.h"
#include "core/frame_context.h"
#include "ecs/scene.h"
#include "editor_state.h"
#include "ui/command_item.h"
#include "ui/editor_keys.h"
#include "ui/editor_context.h"
#include "session/project/build_controller.h"
#include "session/play_session.h"
#include "session/scene_session.h"
#include "view/camera_controller_system.h"
#include "io/project/project.h"
#include "overlays/viewport_toolbar.h"
#include "system/render/render_backend.h"
#include "system/render/render_system.h"
#include "ui/editor_dialogs.h"
#include "ui/number_text.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"
#include "build_stamp.h"

#include "vkm_platform/threading/thread_pool.h"
#include "vkm_platform/window/window.h"

namespace Vkm::Engine {

namespace {

constexpr float UNSAVED_DOT = 3.0f;  ///< The radius of the dot that marks unsaved changes, in design pixels.

// valueX is measured from the start of the row, so that the indented rows under Debug line up too.
void aboutRow(float valueX, const char* label, const char* value) {
    const float startX = ImGui::GetCursorPosX();
    ImGui::TextDisabled("%s", label);
    ImGui::SameLine(startX + valueX);
    ImGui::TextUnformatted(value);
}
// Without a step, @p op is null.
void historyItemLabel(char* buf, size_t n, const char* verb, const char* op) {
    snprintf(buf, n, "%s%s%s", verb, op ? " " : "", op ? op : "");
}

using C = EditorCommand;

bool beginBarMenu(const char* title, bool enabled = true) {
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_LABEL);
    const bool open = ImGui::BeginMenu(title, enabled);
    ImGui::PopStyleColor();
    return open;
}

// Why a command on the game's code cannot run.
const char* whyNoBuild(const EditorContext& ec) {
    if (!ec.state.project.open) return "Open a project first";
    if (ec.opening) return "The world is still opening";
    return "This engine has no vkm beside it";
}

void codeItem(EditorContext& ec, const char* label, EditorCommand command) {
    commandItem(ec, label, command);
    if (!canRun(ec, command)) ImGui::SetItemTooltip("%s", whyNoBuild(ec));
}

struct BuildChipFace {
    bool                 running  = false;
    bool                 failed   = false;
    bool                 built    = false;
    const char*          aside    = "";       ///< The text at the right: the key, the count of a running build, or nothing.
    float                tickW    = 0.0f;
    float                pad      = 0.0f;
    const BuildProgress* progress = nullptr;  ///< Null until the build reports some.
};

void drawBuildChipFace(ImVec2 at, ImVec2 size, bool hovered, const BuildChipFace& face) {
    ImDrawList* dl     = ImGui::GetWindowDrawList();
    const float height = size.y;
    const ImVec2 end(at.x + size.x, at.y + size.y);
    const float   round = EditorStyle::px(EditorStyle::RADIUS_BUTTON);
    const ImVec4& fill  = hovered ? EditorStyle::HOVERED : EditorStyle::RAISED;
    const ImVec4& edge  = face.failed ? EditorStyle::DANGER : EditorStyle::HAIRLINE;
    dl->AddRectFilled(at, end, ImGui::GetColorU32(fill), round);
    dl->AddRect(at, end, ImGui::GetColorU32(edge), round);
    const float textY = at.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
    EditorStyle::pushHeadingFont();
    dl->AddText(ImVec2(at.x + face.pad, textY), ImGui::GetColorU32(EditorStyle::TEXT), "Build");
    ImGui::PopFont();
    const float asideRight = at.x + size.x - face.pad;
    if (face.built) {
        const ImVec2 center(asideRight - face.tickW * 0.5f, at.y + height * 0.5f);
        const ImU32 green = ImGui::GetColorU32(EditorStyle::SUCCESS);
        drawEditorIcon(dl, EditorIcon::Check, center, face.tickW * 0.45f, green);
    } else if (face.aside[0] != '\0') {
        EditorStyle::pushCaptionFont();
        const ImVec2 shownSize = ImGui::CalcTextSize(face.aside);
        const bool lit = face.running || hovered;
        const ImVec4& ink = lit ? EditorStyle::TEXT_LABEL : EditorStyle::TEXT_SECONDARY;
        const ImVec2  shownAt(asideRight - shownSize.x, at.y + (height - shownSize.y) * 0.5f);
        dl->AddText(shownAt, ImGui::GetColorU32(ink), face.aside);
        ImGui::PopFont();
    }
    if (!face.running) return;
    const float  inset = EditorStyle::px(EditorStyle::ROW_INSET);
    const float  line  = EditorStyle::px(EditorStyle::RULE_LINE);
    const ImVec2 from(at.x + inset, end.y - 2.0f * line);
    const float wide = size.x - 2.0f * inset;
    dl->AddRectFilled(from, ImVec2(from.x + wide, from.y + line), ImGui::GetColorU32(EditorStyle::FIELD));
    if (face.progress) {
        const float share = static_cast<float>(face.progress->done)
            / static_cast<float>(face.progress->total);
        const ImVec2 filled(from.x + std::round(wide * share), from.y + line);
        dl->AddRectFilled(from, filled, ImGui::GetColorU32(EditorStyle::ACCENT));
    }
}

} // namespace

void EditorMenuBar::drawSelectionItems(EditorContext& ec) {
    commandItem(ec, "Cut", C::CutEntity);
    commandItem(ec, "Copy", C::CopyEntity);
    commandItem(ec, "Paste", C::PasteEntity);
    commandItem(ec, "Duplicate", C::Duplicate);
    commandItem(ec, "Delete", C::DeleteEntity);
    commandItem(ec, "Select All", C::SelectAll);
    commandItem(ec, "Deselect", C::Deselect);
}

void EditorMenuBar::drawPlacingItems(EditorContext& ec) {
    commandItem(ec, "Align With View", C::AlignWithView);
    commandItem(ec, "Align View to Selected", C::AlignViewToSelected);
    commandItem(ec, "Drop to Ground", C::DropToGround);
    commandItem(ec, "Group", C::GroupSelection);
}

void EditorMenuBar::drawRecentProjects(EditorState& state) {
    // Read again only when the list has changed, because each name comes from a project.json.
    if (state.person.recentProjects != m_recentRoots) {
        m_recentRoots = state.person.recentProjects;
        m_recentNames.clear();
        for (const std::string& root : m_recentRoots) {
            const std::optional<Project> project = loadProject(root);
            m_recentNames.push_back(
                project ? project->name : std::filesystem::path(root).filename().string()
            );
        }
    }
    for (size_t i = 0; i < m_recentRoots.size(); ++i) {
        const std::string& root = m_recentRoots[i];
        ImGui::PushID(root.c_str());
        if (ImGui::MenuItem(m_recentNames[i].c_str())) {
            state.shell.changes.request(WorldChange::OpenProject, root);
        }
        ImGui::SetItemTooltip("%s", root.c_str());
        ImGui::PopID();
    }
}

void EditorMenuBar::drawFileMenu(EditorContext& ec) {
    EditorState& state = ec.state;

    if (beginBarMenu("File")) {
        // ImGui makes an item's id from its label, so a ## suffix keeps the same labels apart.
        ImGui::SeparatorText("Project");
        commandItem(ec, "New...", C::NewProject);
        commandItem(ec, "Open...##project", C::OpenProject);
        const bool recentProjects = canRun(ec, C::OpenProject) && !state.person.recentProjects.empty();
        if (beginSubmenu("Open Recent##project", recentProjects)) {
            drawRecentProjects(state);
            ImGui::EndMenu();
        }
        commandItem(ec, "Settings...##project", C::ProjectSettings);
        ImGui::SeparatorText("Scene");
        commandItem(ec, "New", C::NewScene);
        commandItem(ec, "Open...##scene", C::OpenScene);

        const bool haveRecents = canRun(ec, C::OpenScene) && !state.project.recentScenes.empty();
        if (beginSubmenu("Open Recent##scene", haveRecents)) {
            for (const auto& p : state.project.recentScenes) {
                const std::string shortName = std::filesystem::path(p).filename().string();
                ImGui::PushID(p.c_str());
                if (ImGui::MenuItem(shortName.c_str())) {
                    state.shell.changes.request(WorldChange::Open, p);
                }
                ImGui::SetItemTooltip("%s", p.c_str());
                ImGui::PopID();
            }
            ImGui::Separator();
            commandItem(ec, "Clear List", C::ClearRecentScenes);
            ImGui::EndMenu();
        }
        commandItem(ec, "Save", C::Save);
        commandItem(ec, "Save As...", C::SaveAs);
        if (ec.play.isPlaying()) ImGui::TextDisabled("Stop the play session to save");
        ImGui::Separator();
        codeItem(ec, "Build", C::Build);
        codeItem(ec, "Package Game...", C::PackageGame);
        codeItem(ec, "Reload Code", C::ReloadCode);
        ImGui::Separator();
        commandItem(ec, "Exit", C::Quit);
        ImGui::EndMenu();
    }
}

void EditorMenuBar::drawHistory(EditorContext& ec) {
    const CommandStack& commands = ec.state.document.commands;
    // From the oldest to the newest, after the scene as it was opened. The last step done has a tick.
    const int done  = static_cast<int>(commands.undoDepth());
    const int steps = done + static_cast<int>(commands.redoDepth());
    int picked = done;
    ImGuiListClipper clipper;
    clipper.Begin(steps + 1);
    clipper.IncludeItemByIndex(done);
    while (clipper.Step()) {
        for (int step = clipper.DisplayStart; step < clipper.DisplayEnd; ++step) {
            const bool undone = step > done;
            const char* label = step == 0 ? "(as opened)"
                : undone ? commands.redoLabel(static_cast<size_t>(step - done - 1))
                         : commands.undoLabel(static_cast<size_t>(done - step));
            ImGui::PushID(step);
            if (undone) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (ImGui::MenuItem(label, nullptr, step == done)) picked = step;
            if (undone) ImGui::PopStyleColor();
            if (step == done && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
            ImGui::PopID();
        }
    }
    for (int step = done; step > picked; --step) runCommand(ec, C::Undo);
    for (int step = done; step < picked; ++step) runCommand(ec, C::Redo);
}

void EditorMenuBar::drawEditMenu(EditorContext& ec) {
    EditorState& state = ec.state;

    if (beginBarMenu("Edit")) {
        char undoText[80];
        char redoText[80];
        historyItemLabel(undoText, sizeof(undoText), "Undo", state.document.commands.undoLabel());
        historyItemLabel(redoText, sizeof(redoText), "Redo", state.document.commands.redoLabel());
        commandItem(ec, undoText, C::Undo);
        commandItem(ec, redoText, C::Redo);
        const bool anyHistory = state.document.commands.canUndo() || state.document.commands.canRedo();
        if (beginSubmenu("History", anyHistory)) {
            drawHistory(ec);
            ImGui::EndMenu();
        }
        ImGui::Separator();
        drawSelectionItems(ec);
        ImGui::Separator();
        commandItem(ec, "Preferences...", C::OpenPreferences);
        ImGui::EndMenu();
    }
}

void EditorMenuBar::drawViewMenu(EditorContext& ec) {
    EditorState& state = ec.state;

    if (beginBarMenu("View")) {
        commandItem(ec, "Frame", C::Frame);
        commandItem(ec, "Orthographic", C::ToggleOrthographic, ec.cameraController.isOrthographic());
        ImGui::Separator();
        // The view's toolbar, with the same list, is gone while the game has the view.
        if (beginSubmenu("Shading")) {
            ViewportToolbar::shadingRows(state.project.display.mode);
            ImGui::EndMenu();
        }
        if (beginSubmenu("Show")) {
            ViewportToolbar::showRows(ec);
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
}

void EditorMenuBar::drawWindowMenu(EditorContext& ec) {
    EditorState& state = ec.state;
    if (beginBarMenu("Window")) {
        const Panels& shown = state.person.panels;
        commandItem(ec, "Hierarchy", C::ToggleHierarchy, shown.showHierarchy);
        commandItem(ec, "Inspector", C::ToggleInspector, shown.showInspector);
        commandItem(ec, "Assets", C::ToggleAssets, shown.showAssets);
        commandItem(ec, "Render Settings", C::ToggleRenderSettings, shown.showRenderSettings);
        commandItem(ec, "Terrain", C::ToggleTerrain, shown.showTerrain);
        commandItem(ec, "AI Chat", C::ToggleChat, shown.showChat);
        commandItem(ec, "Console", C::ShowConsole);
        ImGui::Separator();
        commandItem(ec, "Hide Editor", C::ToggleEditor);
        commandItem(ec, "Reset Layout", C::ResetLayout);
        ImGui::EndMenu();
    }
}

void EditorMenuBar::drawEntityMenu(EditorContext& ec) {
    // Every item creates or changes an entity.
    if (beginBarMenu("Entity", !ec.opening)) {
        CreateMenu::draw(m_create, ec);
        ImGui::Separator();
        drawPlacingItems(ec);
        ImGui::Separator();
        commandItem(ec, "Save as Prefab", C::SaveAsPrefab);
        ImGui::EndMenu();
    }
}

void EditorMenuBar::drawHelpMenu(EditorContext& ec) {
    if (beginBarMenu("Help")) {
        commandItem(ec, "Keys & Mouse", C::KeysAndMouse);
        commandItem(ec, "About", C::About);
        ImGui::EndMenu();
    }
}

void EditorMenuBar::drawAboutPopup(EditorContext& ec) {
    if (ec.state.shell.requests.consume(Request::About)) ImGui::OpenPopup("##About");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopup("##About")) {
        const float valueX = ImGui::CalcTextSize(VKM_ENGINE_NAME ":").x
            + EditorStyle::px(EditorStyle::GUTTER);
        const auto row = [valueX](const char* label, const char* value) {
            aboutRow(valueX, label, value);
        };

        ImGui::Text("%s  v%s", VKM_ENGINE_NAME, VKM_ENGINE_VERSION);
        ImGui::SameLine();
        ImGui::TextDisabled("%s (%s)", APP_BUILD_DATE, APP_BRANCH);
        ImGui::Separator();

        const BackendInfo backend = ec.renderSystem.backend()->info();
        row("API:",      backend.api.empty()    ? "(unknown)" : backend.api.c_str());
        row("Renderer:", backend.device.empty() ? "(unknown)" : backend.device.c_str());
        const Platform::Window* shown = ec.frame.window.get();
        char window[32];
        std::snprintf(
            window,
            sizeof(window),
            "%d x %d",
            shown ? shown->width() : 0,
            shown ? shown->height() : 0
        );
        row("Window:", window);
        char threads[32];
        std::snprintf(threads, sizeof(threads), "%zu workers", Platform::workerCount());
        row("Threads:", threads);

        ImGui::Separator();

        ImGui::Spacing();
        if (beginFold("Debug", false)) {
            const auto versionRow = [&](const char* label, const char* version, const char* commit) {
                char value[64];
                std::snprintf(value, sizeof(value), "%s @ %.8s", version, commit);
                row(label, value);
            };
            versionRow(VKM_ENGINE_NAME ":", VKM_ENGINE_VERSION, APP_COMMIT_HASH);
#define VKM_ABOUT_ROW(name, version, commit) versionRow(name ":", version, commit);
            VKM_LIBRARIES(VKM_ABOUT_ROW)
#undef VKM_ABOUT_ROW
            ImGui::Spacing();
            row("ImGui:",     IMGUI_VERSION);
            endFold();
        }
        ImGui::EndPopup();
    }
}

void EditorMenuBar::draw(EditorContext& ec, BuildController& build) {
    if (!ImGui::BeginMenuBar()) return;

    EditorState& state = ec.state;

    const float barHeight = EditorStyle::px(EditorStyle::TOP_BAR);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (barHeight - ImGui::GetFrameHeight()) * 0.5f);
    const float gutter = EditorStyle::px(EditorStyle::GUTTER);
    ImGui::SetCursorPosX(gutter);
    if (drawEngineMark(ec.hooks, ImGui::GetFrameHeight())) ImGui::SameLine(0.0f, gutter);

    drawFileMenu(ec);
    drawEditMenu(ec);
    if (state.project.open) {
        drawViewMenu(ec);
        drawWindowMenu(ec);
        drawEntityMenu(ec);
    }
    drawHelpMenu(ec);
    drawAboutPopup(ec);

    // In a narrow window, parts of the title are left out first.
    if (state.project.open) {
        const float gap      = EditorStyle::px(EditorStyle::TITLE_INSET);
        const float menusEnd = ImGui::GetCursorPosX() + gap;
        const float buildX   = drawBuildChip(ec, build);
        const float playW    = PlaybackBar::width(ec);
        const float centered = (ImGui::GetWindowWidth() - playW) * 0.5f;
        const float playX    = std::max(menusEnd, std::min(centered, buildX - gap - playW));
        ImGui::SameLine(playX);
        PlaybackBar::draw(ec);
        drawTitle(state, ec.frame.project, playX + playW + gap, buildX - gap);
    }
    ImGui::EndMenuBar();
}

void EditorMenuBar::drawTitle(const EditorState& state, const Project& edited, float left, float right) {
    const std::string& path    = state.document.path;
    const std::string  project = edited.name.empty() ? "Untitled project" : edited.name;
    const std::string  stem    = path.empty() ? "untitled" : std::filesystem::path(path).stem().string();

    const float side     = ImGui::GetFontSize();
    const float projectW = ImGui::CalcTextSize(project.c_str()).x;
    const float stemW    = ImGui::CalcTextSize(stem.c_str()).x;
    const float dot      = EditorStyle::px(UNSAVED_DOT);
    const float gap      = EditorStyle::px(EditorStyle::PAD);
    const float sceneW   = stemW + gap + dot * 2.0f;
    const float wholeW   = projectW + side + sceneW;

    const bool  whole = right - left >= wholeW;
    const float width = whole ? wholeW : sceneW;
    if (right - left < width) return;
    ImGui::SameLine(right - width);
    ImGui::BeginGroup();
    ImGui::AlignTextToFramePadding();
    if (whole) {
        ImGui::TextColored(EditorStyle::TEXT_LABEL, "%s", project.c_str());
        ImGui::SameLine(0.0f, 0.0f);
        const ImVec2 between = ImGui::GetCursorScreenPos();
        const float  frame   = ImGui::GetFrameHeight();
        ImGui::Dummy(ImVec2(side, frame));
        const ImVec2 chevron(between.x + side * 0.5f, between.y + frame * 0.5f);
        const ImU32 faint = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        drawEditorIcon(ImGui::GetWindowDrawList(), EditorIcon::ChevronRight, chevron, side * 0.30f, faint);
        ImGui::SameLine(0.0f, 0.0f);
    }
    ImGui::TextUnformatted(stem.c_str());
    ImGui::EndGroup();
    const char* where = path.empty() ? "The scene has not been saved yet" : path.c_str();
    ImGui::SetItemTooltip("%s", where);
    if (unsaved(state, edited)) {
        const ImVec2 end = ImGui::GetItemRectMax();
        const ImVec2 center(end.x + gap + dot, (ImGui::GetItemRectMin().y + end.y) * 0.5f);
        ImGui::GetWindowDrawList()->AddCircleFilled(center, dot, ImGui::GetColorU32(EditorStyle::ACCENT));
    }
}

float EditorMenuBar::drawBuildChip(EditorContext& ec, BuildController& build) {
    // In seconds, after a build that succeeded.
    constexpr double BUILT_SHOWN = 3.0;

    using Status = BuildController::Status;
    const bool running = build.status() == Status::Running;
    const bool failed  = build.status() == Status::Failed;
    const bool showing = running || failed;
    BuildChipFace face;
    face.running = running;
    face.failed  = failed;
    face.built   = !showing && build.succeededWithin(BUILT_SHOWN);

    // The part after "Build" is at least as wide as the key, so that the button keeps its width as a build starts and ends.
    const KeyLabel key = keyLabel(ec.state.person.prefs.keybinds.build);
    const std::optional<BuildProgress>& progress = build.progress();
    const bool counting = face.running && progress;
    const CountText count = counting ? countText(progress->done, progress->total) : CountText{};
    face.aside    = face.running ? count.buf : showing || face.built ? "" : key.buf;
    face.progress = progress ? &*progress : nullptr;

    const float height = ImGui::GetFrameHeight();
    face.pad = EditorStyle::px(EditorStyle::GUTTER);
    const float keyGap = EditorStyle::px(EditorStyle::GUTTER);
    EditorStyle::pushHeadingFont();
    const float labelW = ImGui::CalcTextSize("Build").x;
    ImGui::PopFont();
    EditorStyle::pushCaptionFont();
    face.tickW = ImGui::GetTextLineHeight();
    const float countW = counting ? countWidth(progress->total) : 0.0f;
    const float asideW = std::max({ImGui::CalcTextSize(key.buf).x, countW, face.tickW});
    ImGui::PopFont();
    const ImVec2 size(face.pad * 2.0f + labelW + keyGap + asideW, height);
    const float x = ImGui::GetWindowWidth() - size.x - EditorStyle::px(EditorStyle::ISLAND_GAP);
    ImGui::SameLine(x);
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##build", size);
    drawBuildChipFace(at, size, ImGui::IsItemHovered(), face);

    if (showing) ImGui::SetItemTooltip("The vkm command - open the Console's Build view");
    else if (canRun(ec, C::Build)) ImGui::SetItemTooltip("Build the game's code with vkm, and reload it");
    else ImGui::SetItemTooltip("%s", whyNoBuild(ec));
    if (clicked && showing) showConsole(ec.state, ConsoleView::Build);
    else if (clicked)       runCommand(ec, C::Build);
    return x;
}

} // namespace Vkm::Engine

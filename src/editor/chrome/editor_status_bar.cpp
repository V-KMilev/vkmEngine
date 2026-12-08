#include "chrome/editor_status_bar.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#include <imgui.h>

#include "activity.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "debug/error/engine_error_log.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "editor_state.h"
#include "entity_labels.h"
#include "overlays/viewport_toolbar.h"
#include "panels/console/console_panel.h"
#include "ui/editor_context.h"
#include "ui/number_text.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine::EditorStatusBar {

float height() {
    return EditorStyle::px(EditorStyle::STATUS_BAR);
}

namespace {

constexpr int   PATH_LEVELS = 6;       ///< How many entities the path shows, from the active one up.
constexpr float SLOW_RATE   = 30.0f;   ///< Below this many frames a second, the rate is in the warning color.
constexpr float WORK_BAR    = 80.0f;   ///< The width of a progress bar, in design pixels.
constexpr float LIST_BAR    = 160.0f;  ///< The same, in the list of all jobs.

bool step(const char* id, const char* name, bool here) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::CalcTextSize(name).x, ImGui::GetFrameHeight());
    const bool   hit  = ImGui::InvisibleButton(id, size);
    const ImVec4 ink  = here || ImGui::IsItemHovered() ? EditorStyle::TEXT : EditorStyle::TEXT_LABEL;
    const float  midY = at.y + size.y * 0.5f;
    ImGui::GetWindowDrawList()->AddText(
        ImVec2(at.x, midY - ImGui::GetTextLineHeight() * 0.5f),
        ImGui::GetColorU32(ink),
        name
    );
    return hit;
}

void stepSeparator() {
    const float side = ImGui::GetTextLineHeight();
    const ImVec2 at  = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(side, ImGui::GetFrameHeight()));
    const ImVec2 center(at.x + side * 0.5f, at.y + ImGui::GetFrameHeight() * 0.5f);
    drawEditorIcon(
        ImGui::GetWindowDrawList(),
        EditorIcon::ChevronRight,
        center,
        side * 0.30f,
        ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY)
    );
}

void drawSelectionPath(EditorContext& ec) {
    const Scene& scene    = ec.world();
    Selection& selection  = ec.state.document.selection;
    const EntityId active = selection.active();
    const bool entity     = active && scene.isAlive(active);
    if (!entity && !selection.world()) {
        ImGui::TextDisabled("No selection");
        return;
    }

    const float gap = EditorStyle::px(EditorStyle::TIGHT);
    if (step("##world", "World", !entity)) selection.selectWorld();
    if (!entity) return;

    EntityId path[PATH_LEVELS] = {};
    int levels = 0;
    bool deeper = false;
    HierarchyOperations::forSelfAndAncestors(scene, active, [&](EntityId at) {
        if (levels == PATH_LEVELS) {
            deeper = true;
            return false;
        }
        path[levels++] = at;
        return true;
    });
    if (deeper) {
        ImGui::SameLine(0.0f, gap);
        stepSeparator();
        ImGui::SameLine(0.0f, gap);
        ImGui::TextDisabled("...");
    }
    for (int i = levels - 1; i >= 0; --i) {
        ImGui::SameLine(0.0f, gap);
        stepSeparator();
        ImGui::SameLine(0.0f, gap);
        ImGui::PushID(i);
        if (step("##step", entityName(scene, path[i]).buf, i == 0)) selection.select(path[i]);
        ImGui::PopID();
    }

    const size_t others = selection.entities().size() - 1;
    if (others > 0) {
        ImGui::SameLine(0.0f, EditorStyle::px(EditorStyle::PAD));
        ImGui::TextDisabled("+%zu", others);
        ImGui::SetItemTooltip("%zu more selected", others);
    }
}

const char* hintOf(const EditorContext& ec) {
    if (ec.input.gameHasViewport()) return nullptr;
    return ViewportToolbar::hint(ec.state.person.tool);
}

struct Problem {
    const char* id    = nullptr;
    EditorIcon  glyph = EditorIcon::None;
    ImVec4      color;
    const char* what  = nullptr;           ///< What is counted, for the tooltip.
    ConsoleView view  = ConsoleView::Log;  ///< What a click opens.
};

constexpr Problem ERRORS   = {"##errors", EditorIcon::Error, EditorStyle::DANGER, "What the project caused", ConsoleView::Errors};
constexpr Problem WARNINGS = {"##warnings", EditorIcon::Warning, EditorStyle::WARNING, "Warnings this run logged", ConsoleView::Log};

float problemWidth(const char* count) {
    return ImGui::GetTextLineHeight() + EditorStyle::px(EditorStyle::TIGHT) + ImGui::CalcTextSize(count).x;
}

void problemCount(const Problem& problem, const char* count, EditorState& state) {
    const float side = ImGui::GetTextLineHeight();
    const float gap  = EditorStyle::px(EditorStyle::TIGHT);
    const ImVec2 size(problemWidth(count), ImGui::GetFrameHeight());
    const ImVec2 at  = ImGui::GetCursorScreenPos();
    const bool   hit = ImGui::InvisibleButton(problem.id, size);
    ImDrawList*  dl  = ImGui::GetWindowDrawList();
    const ImU32  ink = ImGui::GetColorU32(problem.color);
    const float midY = at.y + size.y * 0.5f;
    drawEditorIcon(dl, problem.glyph, ImVec2(at.x + side * 0.5f, midY), side * 0.45f, ink);
    const ImVec2 words(at.x + side + gap, midY - ImGui::GetTextLineHeight() * 0.5f);
    dl->AddText(words, ImGui::IsItemHovered() ? ImGui::GetColorU32(ImGuiCol_Text) : ink, count);
    ImGui::SetItemTooltip("%s - open the Console's %s", problem.what, consoleViewName(problem.view));
    if (hit) showConsole(state, problem.view);
}

struct WorkWords {
    const char* words    = nullptr;
    CountText   count;
    uint32_t    total    = 0;   ///< Sets the width of the column that the count is in.
    char        more[24] = {};  ///< "+N" for N more jobs, or empty.
};

WorkWords workWords(const Activity& activity) {
    WorkWords chip;
    const Activity::Work& first = *activity.begin();
    chip.words = jobWords(first.job);
    chip.count = countText(first.done, first.total);
    chip.total = first.total;
    if (activity.count() > 1) std::snprintf(chip.more, sizeof(chip.more), "+%zu", activity.count() - 1);
    return chip;
}

float workWidth(const WorkWords& chip) {
    const float pad = EditorStyle::px(EditorStyle::GUTTER);
    const float gap = EditorStyle::px(EditorStyle::PAD);
    float wide = pad + ImGui::CalcTextSize(chip.words).x + gap + EditorStyle::px(WORK_BAR) + gap
        + countWidth(chip.total) + pad;
    if (chip.more[0] != '\0') wide += gap + ImGui::CalcTextSize(chip.more).x;
    return wide;
}

void workBar(ImDrawList* dl, ImVec2 at, float wide, const Activity::Work& work) {
    const float tall  = EditorStyle::px(EditorStyle::TIGHT);
    const float share = work.total > 0
        ? static_cast<float>(work.done) / static_cast<float>(work.total)
        : 0.0f;
    const ImU32 track = ImGui::GetColorU32(EditorStyle::FIELD);
    dl->AddRectFilled(at, ImVec2(at.x + wide, at.y + tall), track, tall * 0.5f);
    if (share > 0.0f) {
        const ImVec2 end(at.x + std::round(wide * share), at.y + tall);
        dl->AddRectFilled(at, end, ImGui::GetColorU32(EditorStyle::ACCENT), tall * 0.5f);
    }
}

void workChip(const WorkWords& chip, const Activity& activity) {
    const float  pad  = EditorStyle::px(EditorStyle::GUTTER);
    const float  gap  = EditorStyle::px(EditorStyle::PAD);
    const float  tall = ImGui::GetFrameHeight() - 2.0f * EditorStyle::px(EditorStyle::TIGHT);
    const ImVec2 row  = ImGui::GetCursorScreenPos();
    const ImVec2 size(workWidth(chip), ImGui::GetFrameHeight());
    const bool   hit  = ImGui::InvisibleButton("##work", size);
    ImDrawList*  dl   = ImGui::GetWindowDrawList();

    const ImVec2 min(row.x, row.y + (size.y - tall) * 0.5f);
    const ImVec2 max(row.x + size.x, min.y + tall);
    const ImVec4& fill = ImGui::IsItemHovered() ? EditorStyle::HOVERED : EditorStyle::RAISED;
    dl->AddRectFilled(min, max, ImGui::GetColorU32(fill), tall * 0.5f);
    dl->AddRect(min, max, ImGui::GetColorU32(EditorStyle::HAIRLINE), tall * 0.5f);
    const float textY = row.y + (size.y - ImGui::GetTextLineHeight()) * 0.5f;
    float x = min.x + pad;
    dl->AddText(ImVec2(x, textY), ImGui::GetColorU32(EditorStyle::TEXT), chip.words);
    x += ImGui::CalcTextSize(chip.words).x + gap;
    const float barTall = EditorStyle::px(EditorStyle::TIGHT);
    const float barY    = std::round(row.y + (size.y - barTall) * 0.5f);
    workBar(dl, ImVec2(x, barY), EditorStyle::px(WORK_BAR), *activity.begin());
    x += EditorStyle::px(WORK_BAR) + gap;
    // In a column as wide as the total needs, so that nothing moves while the count grows.
    const float column = countWidth(chip.total);
    const float shown  = ImGui::CalcTextSize(chip.count.buf).x;
    dl->AddText(
        ImVec2(x + column - shown, textY),
        ImGui::GetColorU32(EditorStyle::TEXT_LABEL),
        chip.count.buf
    );
    if (chip.more[0] != '\0') {
        x += column + gap;
        dl->AddText(ImVec2(x, textY), ImGui::GetColorU32(EditorStyle::TEXT_LABEL), chip.more);
    }
    ImGui::SetItemTooltip("Work going on behind - click for the list");
    if (hit) ImGui::OpenPopup("##workList");

    if (!ImGui::BeginPopup("##workList")) return;
    for (const Activity::Work& work : activity) {
        const CountText count = countText(work.done, work.total);
        ImGui::TextUnformatted(jobWords(work.job));
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float lineTall = ImGui::GetTextLineHeight();
        ImGui::Dummy(ImVec2(EditorStyle::px(LIST_BAR), lineTall));
        const ImVec2 bar(at.x, std::round(at.y + (lineTall - barTall) * 0.5f));
        workBar(ImGui::GetWindowDrawList(), bar, EditorStyle::px(LIST_BAR), work);
        ImGui::SameLine();
        ImGui::TextColored(EditorStyle::TEXT_LABEL, "%s", count.buf);
    }
    ImGui::EndPopup();
}

struct RightSide {
    size_t    errors          = 0;
    size_t    warnings        = 0;
    float     rate            = 0.0f;  ///< In frames a second.
    char      errorText[24]   = {};
    char      warningText[24] = {};
    char      rateText[24]    = {};
    WorkWords work;
    float     width           = 0.0f;  ///< Of all of it, with the spaces between.
};

RightSide measureRight(
    const EditorContext& ec,
    const ConsolePanel& console,
    const Activity& activity,
    float spacing
) {
    RightSide right;
    right.errors   = ec.frame.errors.entries().size();
    right.warnings = console.warnings();
    right.rate     = ec.frame.clock.frameRate();
    std::snprintf(right.errorText, sizeof(right.errorText), "%zu", right.errors);
    std::snprintf(right.warningText, sizeof(right.warningText), "%zu", right.warnings);
    std::snprintf(right.rateText, sizeof(right.rateText), "%.0f FPS", right.rate);
    right.width = ImGui::CalcTextSize(right.rateText).x;
    if (right.errors > 0)   right.width += problemWidth(right.errorText) + spacing;
    if (right.warnings > 0) right.width += problemWidth(right.warningText) + spacing;
    if (activity.count() > 0) {
        right.work = workWords(activity);
        right.width += workWidth(right.work) + spacing;
    }
    return right;
}

void drawRight(const RightSide& right, EditorState& state, const Activity& activity) {
    if (right.errors > 0) {
        problemCount(ERRORS, right.errorText, state);
        ImGui::SameLine();
    }
    if (right.warnings > 0) {
        problemCount(WARNINGS, right.warningText, state);
        ImGui::SameLine();
    }
    if (activity.count() > 0) {
        workChip(right.work, activity);
        ImGui::SameLine();
    }
    const ImVec4 rateInk = right.rate < SLOW_RATE ? EditorStyle::WARNING : EditorStyle::TEXT_SECONDARY;
    ImGui::TextColored(rateInk, "%s", right.rateText);
}

void drawLeft(EditorContext& ec, float rightStart) {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float width   = ImGui::GetWindowWidth();
    ImGui::SetCursorPosX(EditorStyle::px(EditorStyle::TITLE_INSET));
    ImGui::AlignTextToFramePadding();
    if (ec.opening) {
        const std::string& name = ec.frame.project.name;
        const char* what = name.empty() ? "the project" : name.c_str();
        ImGui::TextColored(EditorStyle::TEXT_LABEL, "Opening %s", what);
    } else {
        drawSelectionPath(ec);
    }
    ImGui::SameLine();
    const float pathEnd = ImGui::GetCursorPosX();

    if (const char* hint = hintOf(ec)) {
        const float hintW = ImGui::CalcTextSize(hint).x;
        const float hintX = std::max(pathEnd + spacing, (width - hintW) * 0.5f);
        if (!ec.opening && hintX + hintW + spacing <= rightStart) {
            ImGui::SameLine(hintX);
            ImGui::TextColored(EditorStyle::TEXT_SECONDARY, "%s", hint);
        }
    }
}

} // namespace

void draw(EditorContext& ec, ConsolePanel& console, const Activity& activity) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(EditorStyle::px(EditorStyle::PAD), 0.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
    EditorStyle::pushCaptionFont();
    ImGui::PushStyleVar(
        ImGuiStyleVar_FramePadding,
        ImVec2(0.0f, EditorStyle::paddingFor(EditorStyle::STATUS_BAR))
    );
    // Nothing would paint its rounded corners.
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);

    if (ImGui::BeginChild("##Status", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar)) {
        const float inset   = EditorStyle::px(EditorStyle::TITLE_INSET);
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        // Measured first, so that the middle knows how much room it has.
        const RightSide right  = measureRight(ec, console, activity, spacing);
        const float rightStart = ImGui::GetWindowWidth() - inset - right.width;
        drawLeft(ec, rightStart);
        ImGui::SameLine(rightStart);
        drawRight(right, ec.state, activity);
    }
    ImGui::EndChild();

    ImGui::PopStyleVar(2);
    ImGui::PopFont();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Vkm::Engine::EditorStatusBar

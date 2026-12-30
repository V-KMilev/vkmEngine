#include "chrome/editor_status_bar.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <imgui.h>

#include "vkm_platform/time/frame_pacer.h"

#include "activity.h"
#include "agent/agent_door.h"
#include "agent/edit_tools.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "debug/error/engine_error_log.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "editor_state.h"
#include "entity_labels.h"
#include "overlays/viewport_toolbar.h"
#include "panels/console/console_panel.h"
#include "terrain_tool.h"
#include "ui/editor_context.h"
#include "ui/editor_keys.h"
#include "ui/number_text.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine::EditorStatusBar {

float height() {
    return EditorStyle::px(EditorStyle::STATUS_BAR);
}

namespace {

constexpr int   PATH_LEVELS = 6;       ///< The most entities the path shows, from the active one up.
constexpr float SLOW_RATE   = 30.0f;   ///< Below this many frames a second, the rate is in the warning color, unless a cap holds it there.
constexpr float WORK_BAR    = 80.0f;   ///< The width of a progress bar, in design pixels.
constexpr float LIST_BAR    = 160.0f;  ///< The same, in the list of all jobs.
constexpr float AGENT_NAME  = 160.0f;  ///< The most that the name of an agent takes, in design pixels.
constexpr float AGENT_STEP  = 240.0f;  ///< The most that the title of its last step takes, in design pixels.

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

// With the spaces around it.
float separatorWidth() {
    return ImGui::GetTextLineHeight() + 2.0f * EditorStyle::px(EditorStyle::TIGHT);
}

void stepSeparator() {
    const float gap  = EditorStyle::px(EditorStyle::TIGHT);
    const float side = ImGui::GetTextLineHeight();
    ImGui::SameLine(0.0f, gap);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(side, ImGui::GetFrameHeight()));
    const ImVec2 center(at.x + side * 0.5f, at.y + ImGui::GetFrameHeight() * 0.5f);
    drawEditorIcon(
        ImGui::GetWindowDrawList(),
        EditorIcon::ChevronRight,
        center,
        side * 0.30f,
        ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY)
    );
    ImGui::SameLine(0.0f, gap);
}

struct SelectionPath {
    EntityId entities[PATH_LEVELS] = {};     ///< Those that are shown, from the active one up.
    int      count                 = 0;
    bool     deeper                = false;  ///< Whether others are above them, which "..." stands for.
    float    nameWidth             = 0.0f;   ///< The most that a name may take. Only the active one's can be wider.
};

// The active entity always shows, and those above it as far as the room goes.
SelectionPath measurePath(const Scene& scene, EntityId active, float room) {
    const float separator = separatorWidth();
    const float dots      = separator + ImGui::CalcTextSize("...").x;
    SelectionPath path;
    HierarchyOperations::forSelfAndAncestors(scene, active, [&](EntityId at) {
        // The dots for what is above it have to fit too.
        const float most = room - separator - (HierarchyOperations::parentOf(scene, at) ? dots : 0.0f);
        const float wide = ImGui::CalcTextSize(entityName(scene, at)).x;
        if (at == active) path.nameWidth = most;
        path.deeper = path.count == PATH_LEVELS || (at != active && wide > most);
        if (path.deeper) return false;
        path.entities[path.count++] = at;
        room -= separator + wide;
        return true;
    });
    return path;
}

void drawSelectionPath(EditorContext& ec, float room) {
    const Scene& scene    = ec.world();
    Selection& selection  = ec.state.document.selection;
    const EntityId active = selection.active();
    const bool entity     = active && scene.isAlive(active);
    if (!entity && !selection.world()) {
        ImGui::TextDisabled("No selection");
        return;
    }

    if (step("##world", "World", !entity)) selection.selectWorld();
    if (selection.world()) return;

    const float pad = EditorStyle::px(EditorStyle::PAD);
    const size_t others = selection.entities().size() - 1;
    char more[24] = {};
    room -= ImGui::CalcTextSize("World").x;
    if (others > 0) {
        std::snprintf(more, sizeof(more), "+%zu", others);
        room -= pad + ImGui::CalcTextSize(more).x;
    }

    const SelectionPath path = measurePath(scene, active, room);
    if (path.deeper) {
        stepSeparator();
        ImGui::TextDisabled("...");
    }
    for (int i = path.count - 1; i >= 0; --i) {
        stepSeparator();
        ImGui::PushID(i);
        const std::string name = elidedLine(entityName(scene, path.entities[i]), path.nameWidth);
        if (step("##step", name.c_str(), i == 0)) selection.select(path.entities[i]);
        ImGui::PopID();
    }

    if (others > 0) {
        ImGui::SameLine(0.0f, pad);
        ImGui::TextDisabled("%s", more);
        itemTip("%zu more selected", others);
    }
}

const char* hintOf(const EditorContext& ec) {
    // A terrain brush says in the view what it does (TerrainToolOverlay::showNotice).
    if (ec.input.gameHasViewport() || terrainToolApplies(ec)) return nullptr;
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
    itemTip("%s - open the Console's %s", problem.what, consoleViewName(problem.view));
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

// The round plate that a chip's words stand on.
bool chipPlate(const char* id, float wide) {
    const float  tall = ImGui::GetFrameHeight() - 2.0f * EditorStyle::px(EditorStyle::TIGHT);
    const ImVec2 row  = ImGui::GetCursorScreenPos();
    const ImVec2 size(wide, ImGui::GetFrameHeight());
    const bool   hit  = ImGui::InvisibleButton(id, size);
    ImDrawList*  dl   = ImGui::GetWindowDrawList();

    const ImVec2 min(row.x, row.y + (size.y - tall) * 0.5f);
    const ImVec2 max(row.x + size.x, min.y + tall);
    const ImVec4& fill = ImGui::IsItemHovered() ? EditorStyle::HOVERED : EditorStyle::RAISED;
    dl->AddRectFilled(min, max, ImGui::GetColorU32(fill), tall * 0.5f);
    dl->AddRect(min, max, ImGui::GetColorU32(EditorStyle::HAIRLINE), tall * 0.5f);
    return hit;
}

void workChip(const WorkWords& chip, const Activity& activity) {
    const float  gap = EditorStyle::px(EditorStyle::PAD);
    const ImVec2 row = ImGui::GetCursorScreenPos();
    const bool   hit = chipPlate("##work", workWidth(chip));
    ImDrawList*  dl  = ImGui::GetWindowDrawList();

    const float textY = row.y + (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) * 0.5f;
    float x = row.x + EditorStyle::px(EditorStyle::GUTTER);
    dl->AddText(ImVec2(x, textY), ImGui::GetColorU32(EditorStyle::TEXT), chip.words);
    x += ImGui::CalcTextSize(chip.words).x + gap;
    const float barTall = EditorStyle::px(EditorStyle::TIGHT);
    const float barY    = std::round(row.y + (ImGui::GetFrameHeight() - barTall) * 0.5f);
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
    itemTip("Work going on behind - click for the list");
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

// Of the agents that work here: the first one's name, and how many others there are.
std::string agentWords(const std::vector<std::string>& names) {
    if (names.empty()) return {};
    const std::string first = elidedLine(names.front().c_str(), EditorStyle::px(AGENT_NAME));
    return names.size() > 1 ? first + " +" + std::to_string(names.size() - 1) : first;
}

float agentWidth(const std::string& words) {
    return ImGui::CalcTextSize(words.c_str()).x + 2.0f * EditorStyle::px(EditorStyle::GUTTER);
}

void agentChip(
    const std::string& words,
    const std::string& lastStep,
    const AgentDoor& agents,
    EditorState& state
) {
    const ImVec2 row = ImGui::GetCursorScreenPos();
    const bool   hit = chipPlate("##agents", agentWidth(words) + ImGui::CalcTextSize(lastStep.c_str()).x);
    const ImVec2 at(row.x + EditorStyle::px(EditorStyle::GUTTER), row.y + (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText(at, ImGui::GetColorU32(EditorStyle::ACCENT), words.c_str());
    dl->AddText(ImVec2(at.x + ImGui::CalcTextSize(words.c_str()).x, at.y), ImGui::GetColorU32(EditorStyle::TEXT), lastStep.c_str());

    constexpr const char* WHO = "AI agents that are connected - click to send them away";
    const char* title = EditTools::newestStep(state.document.commands);
    if (title) itemTip("Last change: %s\nUndo (%s) takes it back\n%s", title, keyLabel(state.person.prefs.keybinds.undo).buf, WHO);
    else       itemTip("%s", WHO);
    if (hit) ImGui::OpenPopup("##agentList");

    if (!ImGui::BeginPopup("##agentList")) return;
    for (const std::string& name : agents.names()) ImGui::TextUnformatted(name.c_str());
    if (actionButton("Send Away", ButtonRole::Plain, buttonWidth("Send Away"))) {
        state.person.prefs.letAgentsIn = false;
        ImGui::CloseCurrentPopup();
    }
    itemTip("Turns off Preferences > AI Agents > Let Agents In");
    ImGui::EndPopup();
}

struct RightSide {
    size_t      errors          = 0;
    size_t      warnings        = 0;
    bool        slow            = false;  ///< Whether the rate is in the warning color.
    char        errorText[24]   = {};
    char        warningText[24] = {};
    char        rateText[24]    = {};
    WorkWords   work;
    std::string agents;
    std::string lastStep;                 ///< What an agent did last. Empty until addLastStep() finds room for it.
    float       width           = 0.0f;   ///< Of all of it, with the spaces between.
};

RightSide measureRight(
    const EditorContext& ec,
    const ConsolePanel& console,
    const Activity& activity,
    const AgentDoor& agents,
    float spacing
) {
    const float rate = ec.frame.clock.frameRate();
    const int   cap  = ec.frame.pacer.rate();
    RightSide right;
    right.errors   = ec.frame.errors.entries().size();
    right.warnings = console.warnings();
    // A cap this low is meant, such as the editor's own while another window has the focus.
    right.slow = rate < SLOW_RATE && (cap == 0 || static_cast<float>(cap) > SLOW_RATE);
    std::snprintf(right.errorText, sizeof(right.errorText), "%zu", right.errors);
    std::snprintf(right.warningText, sizeof(right.warningText), "%zu", right.warnings);
    std::snprintf(right.rateText, sizeof(right.rateText), "%.0f FPS", rate);
    right.width = ImGui::CalcTextSize(right.rateText).x;
    if (right.errors > 0)   right.width += problemWidth(right.errorText) + spacing;
    if (right.warnings > 0) right.width += problemWidth(right.warningText) + spacing;
    if (activity.count() > 0) {
        right.work = workWords(activity);
        right.width += workWidth(right.work) + spacing;
    }
    right.agents = agentWords(agents.names());
    if (!right.agents.empty()) right.width += agentWidth(right.agents) + spacing;
    return right;
}

// What an agent did last, until the person's next step. It gets only the room that all else in the bar leaves.
void addLastStep(RightSide& right, const CommandStack& commands, float room) {
    const char* title = EditTools::newestStep(commands);
    if (right.agents.empty() || !title) return;
    const float most = std::min(EditorStyle::px(AGENT_STEP), room - ImGui::CalcTextSize(": ").x);
    if (most < ImGui::CalcTextSize("...").x) return;
    right.lastStep = ": " + sentenceLine(title, most);
    right.width += ImGui::CalcTextSize(right.lastStep.c_str()).x;
}

void drawRight(const RightSide& right, EditorState& state, const Activity& activity, const AgentDoor& agents) {
    // First, so that a new step moves none of the others.
    if (!right.agents.empty()) {
        agentChip(right.agents, right.lastStep, agents, state);
        ImGui::SameLine();
    }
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
    const ImVec4 rateInk = right.slow ? EditorStyle::WARNING : EditorStyle::TEXT_SECONDARY;
    ImGui::TextColored(rateInk, "%s", right.rateText);
}

// Returns the x where the room behind it begins.
float drawLeft(EditorContext& ec, float rightStart) {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float width   = ImGui::GetWindowWidth();
    ImGui::SetCursorPosX(EditorStyle::px(EditorStyle::TITLE_INSET));
    ImGui::AlignTextToFramePadding();
    if (ec.opening) {
        const std::string& name = ec.frame.project.name;
        const char* what = name.empty() ? "the project" : name.c_str();
        ImGui::TextColored(EditorStyle::TEXT_LABEL, "Opening %s", what);
    } else {
        drawSelectionPath(ec, rightStart - spacing - ImGui::GetCursorPosX());
    }
    ImGui::SameLine();
    const float pathEnd = ImGui::GetCursorPosX();

    if (const char* hint = hintOf(ec)) {
        const float hintW = ImGui::CalcTextSize(hint).x;
        const float hintX = std::max(pathEnd + spacing, (width - hintW) * 0.5f);
        if (!ec.opening && hintX + hintW + spacing <= rightStart) {
            ImGui::SameLine(hintX);
            ImGui::TextColored(EditorStyle::TEXT_SECONDARY, "%s", hint);
            ImGui::SameLine();
        }
    }
    return ImGui::GetCursorPosX();
}

} // namespace

void draw(EditorContext& ec, ConsolePanel& console, const Activity& activity, const AgentDoor& agents) {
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
        // Measured first, so that the rest knows how much room it has.
        RightSide right = measureRight(ec, console, activity, agents, spacing);
        const float rightEnd = ImGui::GetWindowWidth() - inset;
        const float leftEnd  = drawLeft(ec, rightEnd - right.width);
        addLastStep(right, ec.state.document.commands, rightEnd - right.width - leftEnd);
        ImGui::SameLine(rightEnd - right.width);
        drawRight(right, ec.state, activity, agents);
    }
    ImGui::EndChild();

    ImGui::PopStyleVar(2);
    ImGui::PopFont();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Vkm::Engine::EditorStatusBar

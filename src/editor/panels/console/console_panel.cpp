#include "panels/console/console_panel.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdio>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "vkm_log/log_file.h"

#include "debug/error/engine_error_log.h"
#include "session/project/build_controller.h"
#include "search.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

ImVec4 colorOf(Log::Level level) {
    switch (level) {
        case Log::Level::Warning: return EditorStyle::WARNING;
        case Log::Level::Error:
        case Log::Level::Fatal:   return EditorStyle::DANGER;
        case Log::Level::Debug:   return ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        default:                   return ImGui::GetStyleColorVec4(ImGuiCol_Text);
    }
}

constexpr float ROW_TINT = 0.08f;  ///< The share of a level's color that tints the rows of that level.

ImU32 rowTint(const ImVec4& color) { return ImGui::ColorConvertFloat4ToU32(EditorStyle::faded(color, ROW_TINT)); }

void alignRight(float width) {
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width;
    ImGui::SameLine(std::max(right, ImGui::GetCursorPosX()));
}

bool clearButton(const char* tooltip) {
    const float side = ImGui::GetFrameHeight();
    alignRight(side);
    return iconButton("clear", EditorIcon::Trash, tooltip, side);
}

} // namespace

ConsolePanel::ConsolePanel() {
    m_shown.fill(true);
    m_shown[static_cast<size_t>(Log::Level::Debug)] = false;
    m_tail.open(Log::filePath(), Log::runStart());
}

void ConsolePanel::draw(EngineErrorLog& errors, BuildController& build) {
    const size_t errorCount = errors.entries().size();
    char errorsLabel[32];
    const char* errorsName = consoleViewName(ConsoleView::Errors);
    std::snprintf(errorsLabel, sizeof(errorsLabel), "%s %zu", errorsName, errorCount);
    const Segment views[] = {
        {consoleViewName(ConsoleView::Log), nullptr, "Everything this run logged"},
        {
            errorsLabel,
            errorCount > 0 ? &EditorStyle::DANGER : nullptr,
            "What the project caused: a hook that throws, an asset that will not resolve"
        },
        {
            consoleViewName(ConsoleView::Build),
            build.status() == BuildController::Status::Failed ? &EditorStyle::DANGER : nullptr,
            "The vkm command running or last run"
        }
    };
    static_assert(
        std::size(views) == static_cast<size_t>(ConsoleView::Count),
        "a segment per view, in order"
    );
    int chosen = static_cast<int>(m_view);
    segmentedControl("##views", views, static_cast<int>(std::size(views)), &chosen);
    m_view = static_cast<ConsoleView>(chosen);
    ImGui::SameLine();

    m_ownsKeys = false;
    switch (m_view) {
        case ConsoleView::Log:    drawLog(); break;
        case ConsoleView::Errors: drawErrors(errors); break;
        case ConsoleView::Build:  drawBuild(build); break;
        case ConsoleView::Count:  break;
    }
}

void ConsolePanel::drawBuild(BuildController& build) {
    using Status = BuildController::Status;
    const Status status = build.status();
    ImGui::BeginDisabled(status != Status::Running);
    if (ImGui::Button("Stop")) build.stop();
    ImGui::EndDisabled();

    ImGui::SameLine();
    const auto runLine = [&](const ImVec4& color, const char* state) {
        const float room = ImGui::GetContentRegionAvail().x;
        ImGui::TextColored(color, "%s", elidedLine((build.command() + state).c_str(), room).c_str());
    };
    const ImVec4 quiet = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    switch (status) {
        case Status::Idle:      ImGui::TextDisabled("Nothing run yet"); break;
        case Status::Running:   runLine(quiet, " ..."); break;
        case Status::Stopping:  runLine(quiet, " - stopping ..."); break;
        case Status::Succeeded: runLine(EditorStyle::SUCCESS, " - done"); break;
        case Status::Failed:    runLine(EditorStyle::DANGER, " - failed"); break;
        case Status::Stopped:   runLine(EditorStyle::WARNING, " - stopped"); break;
    }

    ImGui::Separator();
    const bool output = ImGui::BeginChild(
        "##output",
        ImVec2(0.0f, 0.0f),
        ImGuiChildFlags_None,
        ImGuiWindowFlags_HorizontalScrollbar
    );
    if (!output) {
        ImGui::EndChild();
        return;
    }
    const std::vector<std::string>& lines = build.lines();
    const std::string& partial = build.partial();
    // A compiler points at a word by an arrow in the line under it, which stands there only when every letter is equally wide.
    EditorStyle::pushCodeFont();
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(lines.size()) + (partial.empty() ? 0 : 1));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const std::string& line = i < static_cast<int>(lines.size()) ? lines[i] : partial;
            const bool error   = line.find("error") != std::string::npos;
            const bool warning = line.find("warning") != std::string::npos;
            const bool marked  = error || warning;
            const ImVec4& color = error ? EditorStyle::DANGER : EditorStyle::WARNING;
            if (marked) ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(line.c_str());
            if (marked) ImGui::PopStyleColor();
        }
    }
    ImGui::PopFont();
    // A new run always starts at the end.
    const bool newRun = build.runs() != m_buildRuns;
    if (newRun || ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
    m_buildRuns = build.runs();
    ImGui::EndChild();
}

void ConsolePanel::filterLines() {
    uint32_t levels = 0;
    for (size_t level = 0; level < m_shown.size(); ++level) {
        if (m_shown[level]) levels |= 1u << level;
    }
    if (levels != m_filteredLevels || m_filteredSearch != m_search) {
        m_filteredLevels = levels;
        m_filteredSearch = m_search;
        m_filtered       = 0;
        m_visible.clear();
    }
    for (; m_filtered < m_tail.size(); ++m_filtered) {
        if (!m_shown[static_cast<size_t>(m_tail.level(m_filtered))]) continue;
        if (m_search[0]) {
            const LogLine line = m_tail.line(m_filtered);
            if (!matchesFilter(line.text, m_search) && !matchesFilter(line.category, m_search)) continue;
        }
        m_visible.push_back(m_filtered);
    }
}

void ConsolePanel::clearLog() {
    m_tail.clear();
    m_visible.clear();
    m_filtered = 0;
    m_selected = NONE;
    m_seen     = 0;
}

size_t ConsolePanel::unseenLines() const {
    const auto unseen = std::lower_bound(m_visible.begin(), m_visible.end(), m_seen);
    return static_cast<size_t>(m_visible.end() - unseen);
}

void ConsolePanel::drawLog() {
    drawLogBar();
    if (m_visible.empty()) {
        emptyStateHeading(EditorIcon::Search, "Nothing to show", "No logged line matches the filters.", 0);
        return;
    }
    const bool selected = m_selected != NONE;
    const LogLine line = selected ? m_tail.line(m_selected) : LogLine{};
    const std::optional<ImVec2> corner = drawLines(selected ? &line : nullptr);
    if (!corner) return;
    if (selected) drawDetail(line);
    if (const size_t unseen = unseenLines(); unseen > 0) drawUnseen(*corner, unseen);
}

void ConsolePanel::drawLogBar() {
    searchField("##search", m_search, sizeof(m_search), EditorStyle::px(EditorStyle::SEARCH_WIDTH));
    if (!m_tail.path().empty()) itemTip("%s", m_tail.path().string().c_str());
    drawLevelChips();
    filterLines();

    const float side    = ImGui::GetFrameHeight();
    const float buttons = side * 2.0f + ImGui::GetStyle().ItemSpacing.x;
    flowTo(buttons);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttons);
    ImGui::BeginDisabled(m_visible.empty());
    if (iconButton("copyShown", EditorIcon::Copy, "Copy the lines shown", side)) {
        std::string all;
        for (const size_t i : m_visible) all.append(m_tail.line(i).text) += '\n';
        ImGui::SetClipboardText(all.c_str());
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const char* clearTip = "Clear the log here, filtered lines too (the file keeps them)";
    if (iconButton("clear", EditorIcon::Trash, clearTip, side)) clearLog();
}

void ConsolePanel::drawLevelChips() {
    // Errors includes the fatal lines.
    const auto& counts = m_tail.counts();
    const auto chip = [&](const char* name, Log::Level from, Log::Level to, const char* tip) {
        size_t shown = 0;
        for (size_t level = static_cast<size_t>(from); level <= static_cast<size_t>(to); ++level) {
            shown += counts[level];
        }
        const size_t first = static_cast<size_t>(from);
        char label[48];
        std::snprintf(label, sizeof(label), "%s %zu###level%zu", name, shown, first);
        flowTo(ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f);
        if (toggleChip(label, &m_shown[static_cast<size_t>(to)], colorOf(to))) {
            for (size_t level = first; level < static_cast<size_t>(to); ++level) {
                m_shown[level] = m_shown[static_cast<size_t>(to)];
            }
        }
        if (tip) itemTip("%s", tip);
    };
    chip("Debug", Log::Level::Debug, Log::Level::Debug, "The engine's chatter");
    chip("Info", Log::Level::Info, Log::Level::Info, nullptr);
    chip("Warnings", Log::Level::Warning, Log::Level::Warning, nullptr);
    chip("Errors", Log::Level::Error, Log::Level::Fatal, nullptr);
}

std::optional<ImVec2> ConsolePanel::drawLines(const LogLine* selected) {
    // Leave room under the list for the whole text of the selected line.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float detail = selected
        ? ImGui::GetTextLineHeightWithSpacing() * 3.0f + style.WindowPadding.y * 2.0f + style.ItemSpacing.y
        : 0.0f;
    const ImGuiTableFlags table = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX
        | ImGuiTableFlags_SizingFixedFit;
    // A line that the list cuts is then not cut by the panel's edge.
    const float foot = detail > 0.0f ? detail : EditorStyle::px(EditorStyle::PAD);
    if (!ImGui::BeginTable("##lines", 4, table, ImVec2(0.0f, -foot))) return std::nullopt;
    ImGui::TableSetupColumn("##level", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize());
    ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("From", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Message", ImGuiTableColumnFlags_WidthFixed);
    // When the user has scrolled up to read, new lines must not move the list. A line's details make the list lower, so where its end was last counts as the end too.
    const float scroll = ImGui::GetScrollY();
    const bool  atEnd  = scroll >= std::min(m_end, ImGui::GetScrollMaxY()) - 1.0f;
    m_end = atEnd ? scroll : FLT_MAX;

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(m_visible.size()));
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const size_t index = m_visible[static_cast<size_t>(row)];
            drawLine(m_tail.line(index), index);
        }
    }

    // The bar under a wide line moves the end too. While a line is selected only a new one moves the list, as a click must leave its line under the pointer.
    if (m_toEnd || (atEnd && (m_selected == NONE || unseenLines() > 0))) ImGui::SetScrollHereY(1.0f);
    if (m_toEnd || atEnd) m_seen = m_tail.size();
    m_toEnd = false;

    // Inside the table, because its scrolling area is the window that has the keyboard.
    const bool focused = ImGui::IsWindowFocused() && !ImGui::GetIO().WantTextInput;
    ImGui::EndTable();
    const ImVec2 corner = ImGui::GetItemRectMax();
    if (focused && selected) selectWithKeys(*selected);
    return corner;
}

void ConsolePanel::drawLine(const LogLine& line, size_t index) {
    const ImVec4 tone = colorOf(line.level);
    ImGui::TableNextRow();
    if (line.level >= Log::Level::Warning) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, rowTint(tone));
    ImGui::PushID(static_cast<int>(index));
    ImGui::TableNextColumn();
    if (line.level >= Log::Level::Warning) {
        const EditorIcon glyph = line.level == Log::Level::Warning ? EditorIcon::Warning : EditorIcon::Error;
        inlineIcon(glyph, ImGui::GetFontSize(), ImGui::ColorConvertFloat4ToU32(tone));
    }
    ImGui::TableNextColumn();
    // Only the time of day.
    const std::string clock(line.time.size() > 11 ? line.time.substr(11) : line.time);
    const ImGuiSelectableFlags across = ImGuiSelectableFlags_SpanAllColumns
        | ImGuiSelectableFlags_AllowOverlap;
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    if (ImGui::Selectable(clock.c_str(), index == m_selected, across)) m_selected = index;
    ImGui::PopStyleColor();
    if (ImGui::BeginPopupContextItem("##line")) {
        if (ImGui::MenuItem("Copy Line")) ImGui::SetClipboardText(std::string(line.text).c_str());
        ImGui::EndPopup();
    }
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", std::string(line.category).c_str());
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, tone);
    ImGui::TextUnformatted(line.text.data(), line.text.data() + line.text.size());
    ImGui::PopStyleColor();
    if (line.repeats > 1) {
        ImGui::SameLine();
        ImGui::TextDisabled("x%u", line.repeats);
    }
    ImGui::PopID();
}

void ConsolePanel::selectWithKeys(const LogLine& selected) {
    m_ownsKeys = true;
    const bool up   = ImGui::IsKeyPressed(ImGuiKey_UpArrow);
    const bool down = ImGui::IsKeyPressed(ImGuiKey_DownArrow);
    if (up || down) {
        const auto at = std::lower_bound(m_visible.begin(), m_visible.end(), m_selected);
        if (at != m_visible.end() && *at == m_selected) {
            if (up && at != m_visible.begin()) m_selected = *std::prev(at);
            if (down && std::next(at) != m_visible.end()) m_selected = *std::next(at);
        }
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C)) {
        ImGui::SetClipboardText(std::string(selected.text).c_str());
    }
}

void ConsolePanel::drawDetail(const LogLine& selected) {
    const std::string text(selected.text);
    if (ImGui::BeginChild("##detail", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders)) {
        const float side = ImGui::GetFrameHeight();
        ImGui::TextDisabled(
            "%s  %s",
            std::string(selected.time).c_str(),
            std::string(selected.category).c_str()
        );
        alignRight(side);
        if (iconButton("copyLine", EditorIcon::Copy, "Copy this line (Ctrl+C)", side)) {
            ImGui::SetClipboardText(text.c_str());
        }
        ImGui::PushStyleColor(ImGuiCol_Text, colorOf(selected.level));
        ImGui::TextWrapped("%s", text.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
}

void ConsolePanel::drawUnseen(ImVec2 corner, size_t count) {
    // Drawn last, so that the cursor is left after an item. Moved back without one, ImGui would stop with a layout error.
    char label[48];
    std::snprintf(label, sizeof(label), "%zu new###toEnd", count);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float spacing = style.ItemSpacing.x;
    const ImVec2 size = pillSize(label);
    const float inset = style.ScrollbarSize + spacing;
    ImGui::SetCursorScreenPos(ImVec2(corner.x - size.x - inset, corner.y - size.y - spacing));
    // In a window of its own over the list, which is one too and would take the click.
    if (ImGui::BeginChild("##unseen", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground)) {
        if (pillButton(label)) m_toEnd = true;
    }
    ImGui::EndChild();
}

void ConsolePanel::drawErrors(EngineErrorLog& errors) {
    searchField("##search", m_search, sizeof(m_search), EditorStyle::px(EditorStyle::SEARCH_WIDTH));
    if (clearButton("Forget the errors listed here")) errors.clearAll();

    const auto& entries = errors.entries();
    if (entries.empty()) {
        const char* detail = "A failure the project causes - a hook that throws, an asset that will not "
            "resolve - is listed here, newest first.";
        emptyStateHeading(EditorIcon::Check, "No errors", detail, 0);
        return;
    }

    const ImGuiTableFlags table = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY
        | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_BordersInnerV;
    if (!ImGui::BeginTable("##errors", 3, table)) return;
    ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("What", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Count", ImGuiTableColumnFlags_WidthFixed);
    bool any = false;
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        const EngineErrorLog::Entry& e = *it;
        if (m_search[0] && !matchesFilter(e.message.c_str(), m_search)
            && !matchesFilter(e.source.c_str(), m_search) && !matchesFilter(e.category.c_str(), m_search)) {
            continue;
        }
        any = true;
        ImGui::TableNextRow();
        // Not its row, which changes when old errors are dropped, so a click ends on the error that it began on.
        ImGui::PushID(static_cast<int>(e.number));
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", e.time.c_str());
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", e.category.c_str());
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::DANGER);
        ImGui::TextWrapped("%s", e.source.c_str());
        ImGui::PopStyleColor();
        ImGui::TextWrapped("%s", e.message.c_str());
        if (ImGui::BeginPopupContextItem("##error")) {
            if (ImGui::MenuItem("Copy")) ImGui::SetClipboardText((e.source + ": " + e.message).c_str());
            ImGui::EndPopup();
        }
        ImGui::TableNextColumn();
        if (e.repeatCount > 1) ImGui::TextDisabled("x%u", e.repeatCount);
        ImGui::PopID();
    }
    ImGui::EndTable();
    if (!any) ImGui::TextDisabled("No error matches the search.");
}

} // namespace Vkm::Engine

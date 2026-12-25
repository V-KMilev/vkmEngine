#include "ui/widgets/lists.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/style/editor_style.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

constexpr size_t SEARCH_FROM       = 8;       ///< A list with more rows than this gets a search field.
constexpr int    SEARCH_LIST_ROWS  = 16;      ///< How many rows the list shows before it scrolls.
constexpr float  SEARCH_LIST_WIDTH = 360.0f;  ///< The widest a list grows when its field is narrower, in design pixels.

} // namespace

bool matchesFilter(std::string_view text, std::string_view filter) {
    const auto same = [](char a, char b) {
        return tolower(static_cast<unsigned char>(a)) == tolower(static_cast<unsigned char>(b));
    };
    return filter.empty()
        || std::search(text.begin(), text.end(), filter.begin(), filter.end(), same) != text.end();
}

void nothingMatches() { ImGui::TextDisabled("Nothing matches the search."); }

bool beginSearchCombo(const char* id, const char* preview, EditorIcon glyph, MixedParts mixed) {
    // ImGui keeps the list at least as wide as the field.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float rows   = static_cast<float>(SEARCH_LIST_ROWS) * ImGui::GetTextLineHeightWithSpacing();
    const float search = ImGui::GetFrameHeightWithSpacing() + style.ItemSpacing.y;
    const float height = style.WindowPadding.y * 2.0f + search + rows;
    const float width  = std::max(ImGui::CalcItemWidth(), EditorStyle::px(SEARCH_LIST_WIDTH));
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(width, height));
    return beginCombo(id, preview, glyph, mixed);
}

int searchComboRows(const std::vector<ComboRow>& rows) {
    const char* needle  = listSearch(rows.size() > SEARCH_FROM);
    const bool narrowed = needle[0] != '\0';
    std::vector<int> shown;
    shown.reserve(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        if (matchesFilter(rows[i].label.c_str(), needle)) shown.push_back(static_cast<int>(i));
    }
    if (narrowed && shown.empty()) nothingMatches();

    // Drawn here instead of by ImGui, so that they can be cut in their middle.
    int picked = -1;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink   = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 faint = ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(shown.size()));
    while (clipper.Step()) {
        for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
            const ComboRow& row = rows[static_cast<size_t>(shown[k])];
            const float step    = EditorStyle::px(EditorStyle::INDENT);
            const float indent  = narrowed ? 0.0f : static_cast<float>(row.indent) * step;
            ImGui::PushID(shown[k]);
            if (indent > 0.0f) ImGui::Indent(indent);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float room = ImGui::GetContentRegionAvail().x;
            const ImVec2 words = ImGui::CalcTextSize(row.label.c_str());
            const ImGuiSelectableFlags span = ImGuiSelectableFlags_SpanAvailWidth;
            if (ImGui::Selectable("##row", row.selected, span, ImVec2(words.x, words.y))) picked = shown[k];
            const bool cut = drawElided(dl, at, row.dim ? faint : ink, row.label, room);
            if (cut) ImGui::SetItemTooltip("%s", row.label.c_str());
            if (row.tip) ImGui::SetItemTooltip("%s", row.tip);
            if (indent > 0.0f) ImGui::Unindent(indent);
            ImGui::PopID();
        }
    }
    return picked;
}

namespace {

// In design pixels.
constexpr float PICKER_RAIL_WIDTH  = 140.0f;
constexpr float PICKER_LIST_HEIGHT = 420.0f;
constexpr float PICKER_CELL_HEIGHT = 34.0f;
constexpr float PICKER_GLYPH_CHIP  = 26.0f;   ///< The side of the plate behind an item's icon.

bool sectionOffers(const SectionedPicker& picker, int section) {
    const auto inSection = [&](const PickerItem& item) { return item.section == section; };
    return std::any_of(picker.items.begin(), picker.items.end(), inSection);
}

void listShown(SectionedPicker& picker) {
    picker.shown.clear();
    const bool searching = picker.search[0] != '\0';
    const int  sections  = static_cast<int>(picker.sections.size());
    for (int section = 0; section < sections; ++section) {
        if (!searching && picker.section != SectionedPicker::ALL && picker.section != section) continue;
        for (size_t i = 0; i < picker.items.size(); ++i) {
            const PickerItem& item = picker.items[i];
            if (item.section != section || !matchesFilter(item.label.c_str(), picker.search)) continue;
            picker.shown.push_back(static_cast<int>(i));
        }
    }
}

bool pickerSection(const char* label, bool chosen) {
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const float width  = ImGui::GetContentRegionAvail().x;
    const float height = EditorStyle::px(EditorStyle::LIST_ROW);
    const bool clicked = ImGui::InvisibleButton(label, ImVec2(width, height));
    ImDrawList* dl     = ImGui::GetWindowDrawList();
    if (chosen || ImGui::IsItemHovered()) {
        const ImVec4& fill = chosen ? EditorStyle::RAISED : ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered);
        const ImVec2  max(at.x + width, at.y + height);
        dl->AddRectFilled(at, max, ImGui::GetColorU32(fill), EditorStyle::px(EditorStyle::RADIUS_FIELD));
    }
    const ImU32 ink = ImGui::GetColorU32(chosen ? EditorStyle::TEXT : EditorStyle::TEXT_LABEL);
    const ImVec2 textAt(
        at.x + EditorStyle::px(EditorStyle::PAD),
        at.y + (height - ImGui::GetTextLineHeight()) * 0.5f
    );
    dl->AddText(textAt, ink, label);
    return clicked;
}

void pickerHeading(const char* heading, bool& first) {
    if (!first) ImGui::Dummy(ImVec2(0.0f, EditorStyle::px(EditorStyle::TIGHT)));
    first = false;
    EditorStyle::pushCaptionFont();
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_SECONDARY);
    ImGui::TextUnformatted(heading);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

bool pickerChip(const PickerItem& item) {
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const float height = EditorStyle::px(EditorStyle::FIELD_HEIGHT);
    const float side   = ImGui::GetFontSize();
    const float pad    = EditorStyle::px(EditorStyle::PAD);
    const float textX  = pad + side + EditorStyle::px(EditorStyle::TIGHT);
    const float width  = textX + ImGui::CalcTextSize(item.label.c_str()).x + pad + height * 0.25f;
    const bool clicked = ImGui::InvisibleButton("##chip", ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    if (item.tip) ImGui::SetItemTooltip("%s", item.tip);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 max(at.x + width, at.y + height);
    const float  round = height * 0.5f;
    const float  midY  = at.y + height * 0.5f;
    dl->AddRectFilled(
        at,
        max,
        ImGui::GetColorU32(hovered ? EditorStyle::HOVERED : EditorStyle::RAISED),
        round
    );
    dl->AddRect(at, max, ImGui::GetColorU32(EditorStyle::HAIRLINE), round);
    const ImU32 glyph = ImGui::GetColorU32(EditorStyle::TEXT_LABEL);
    drawEditorIcon(dl, item.icon, ImVec2(at.x + pad + side * 0.5f, midY), side * 0.40f, glyph);
    const ImVec2 textAt(at.x + textX, midY - ImGui::GetTextLineHeight() * 0.5f);
    dl->AddText(textAt, ImGui::GetColorU32(EditorStyle::TEXT_NAME), item.label.c_str());
    return clicked;
}

bool pickerCell(const PickerItem& item, float width, bool hot, bool& hovered) {
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const float height = EditorStyle::px(PICKER_CELL_HEIGHT);
    const bool clicked = ImGui::InvisibleButton("##item", ImVec2(width, height));
    hovered = ImGui::IsItemHovered();
    if (item.tip) ImGui::SetItemTooltip("%s", item.tip);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 max(at.x + width, at.y + height);
    const float round = EditorStyle::px(EditorStyle::RADIUS_FIELD);
    if (hot) dl->AddRectFilled(at, max, ImGui::GetColorU32(EditorStyle::ACCENT_TINT), round);
    const float  chip  = EditorStyle::px(PICKER_GLYPH_CHIP);
    const float  inset = (height - chip) * 0.5f;
    const ImVec2 chipMin(at.x + inset, at.y + inset);
    const ImVec2 chipMax(chipMin.x + chip, chipMin.y + chip);
    dl->AddRectFilled(chipMin, chipMax, ImGui::GetColorU32(EditorStyle::HOVERED), round);
    const float  midY  = at.y + height * 0.5f;
    const ImU32  glyph = ImGui::GetColorU32(hot ? EditorStyle::TEXT : EditorStyle::TEXT_LABEL);
    drawEditorIcon(dl, item.icon, ImVec2(chipMin.x + chip * 0.5f, midY), ImGui::GetFontSize() * 0.42f, glyph);
    const float textX = chipMax.x + EditorStyle::px(EditorStyle::PAD);
    const ImVec2 textAt(textX, midY - ImGui::GetTextLineHeight() * 0.5f);
    const ImU32 ink = ImGui::GetColorU32(hot ? EditorStyle::TEXT : EditorStyle::TEXT_NAME);
    drawElided(dl, textAt, ink, item.label, max.x - EditorStyle::px(EditorStyle::PAD) - textX);
    return clicked;
}

float pickerKeyWidth(const char* key, const char* does) {
    EditorStyle::pushCaptionFont();
    const float pad   = EditorStyle::px(EditorStyle::TIGHT);
    const float width = ImGui::CalcTextSize(key).x + pad * 3.0f + EditorStyle::px(EditorStyle::PAD)
        + ImGui::CalcTextSize(does).x;
    ImGui::PopFont();
    return width;
}

void pickerKey(const char* key, const char* does) {
    EditorStyle::pushCaptionFont();
    ImDrawList*  dl    = ImGui::GetWindowDrawList();
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const ImVec2 words = ImGui::CalcTextSize(key);
    const float  pad   = EditorStyle::px(EditorStyle::TIGHT);
    const ImVec2 max(at.x + words.x + pad * 2.0f, at.y + words.y);
    dl->AddRectFilled(at, max, ImGui::GetColorU32(EditorStyle::RAISED), pad);
    dl->AddRect(at, max, ImGui::GetColorU32(EditorStyle::HAIRLINE_STRONG), pad);
    ImGui::SetCursorScreenPos(ImVec2(at.x + pad, at.y));
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_LABEL);
    ImGui::TextUnformatted(key);
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, pad + EditorStyle::px(EditorStyle::PAD));
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_SECONDARY);
    ImGui::TextUnformatted(does);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

bool drawPickerSearch(SectionedPicker& picker, float width, const char* hint, bool keys) {
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool typed  = picker.search[0] != '\0';
    const bool escape = keys && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    const bool moved  = searchField("##search", picker.search, sizeof(picker.search), width, hint);
    if (ImGui::IsItemActive()) {
        ImGui::GetCurrentContext()->ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Up) | (1 << ImGuiDir_Down);
    }
    if (escape && !typed) ImGui::CloseCurrentPopup();
    return moved;
}

bool drawPickerSections(SectionedPicker& picker, const ImVec2& size, bool searching) {
    bool moved = false;
    ImGui::BeginChild("##sections", size);
    if (pickerSection("All", searching || picker.section == SectionedPicker::ALL)) {
        picker.section   = SectionedPicker::ALL;
        picker.search[0] = '\0';
        moved            = true;
    }
    for (int section = 0; section < static_cast<int>(picker.sections.size()); ++section) {
        if (!sectionOffers(picker, section)) continue;
        if (pickerSection(
            picker.sections[static_cast<size_t>(section)],
            !searching && picker.section == section
        )) {
            picker.section   = section;
            picker.search[0] = '\0';
            moved            = true;
        }
    }
    ImGui::EndChild();
    return moved;
}

bool stepPickerHot(SectionedPicker& picker, bool keys, bool moved) {
    const auto hotAt = std::find(picker.shown.begin(), picker.shown.end(), picker.hot);
    if (moved || hotAt == picker.shown.end()) picker.hot = picker.shown.empty() ? -1 : picker.shown.front();
    if (!keys || picker.hot < 0) return false;
    const auto at   = std::find(picker.shown.begin(), picker.shown.end(), picker.hot);
    const bool down = ImGui::IsKeyPressed(ImGuiKey_DownArrow) && at + 1 != picker.shown.end();
    const bool up   = ImGui::IsKeyPressed(ImGuiKey_UpArrow) && at != picker.shown.begin();
    if (down) picker.hot = *(at + 1);
    if (up)   picker.hot = *(at - 1);
    return down || up;
}

const PickerItem* drawPickerRecent(const SectionedPicker& picker, bool& first) {
    const PickerItem* picked = nullptr;
    pickerHeading("Recent", first);
    for (size_t k = 0; k < picker.recent.size(); ++k) {
        if (k > 0) ImGui::SameLine();
        const PickerItem& item = picker.items[static_cast<size_t>(picker.recent[k])];
        ImGui::PushID(static_cast<int>(k));
        if (pickerChip(item)) picked = &item;
        ImGui::PopID();
    }
    return picked;
}

const PickerItem* drawPickerItems(SectionedPicker& picker, const ImVec2& size, bool searching, bool stepped) {
    const PickerItem* picked = nullptr;
    ImGui::BeginChild("##items", size);
    const bool headed = searching || picker.section == SectionedPicker::ALL;
    bool first = true;
    if (headed && !searching && !picker.recent.empty()) picked = drawPickerRecent(picker, first);
    const float cellWidth = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    const bool pointed = ImGui::GetIO().MouseDelta.x != 0.0f || ImGui::GetIO().MouseDelta.y != 0.0f;
    int section = -1;
    int column  = 0;
    for (const int index : picker.shown) {
        const PickerItem& item = picker.items[static_cast<size_t>(index)];
        if (item.section != section) {
            section = item.section;
            column  = 0;
            if (headed) pickerHeading(picker.sections[static_cast<size_t>(section)], first);
        }
        if (column == 1) ImGui::SameLine();
        bool hovered = false;
        ImGui::PushID(index);
        if (pickerCell(item, cellWidth, index == picker.hot, hovered)) picked = &item;
        ImGui::PopID();
        if (hovered && pointed) picker.hot = index;
        if (stepped && index == picker.hot) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
        column = 1 - column;
    }
    if (picker.shown.empty()) {
        if (searching) nothingMatches();
        else           ImGui::TextDisabled("Nothing more to add");
    }
    ImGui::EndChild();
    return picked;
}

} // namespace

const PickerItem* drawSectionedPicker(SectionedPicker& picker, const char* hint, const char* enter) {
    const float width  = EditorStyle::px(EditorStyle::PICKER_WIDTH);
    const float height = EditorStyle::px(PICKER_LIST_HEIGHT);
    const bool  keys   = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

    bool moved = drawPickerSearch(picker, width, hint, keys);
    const bool searching = picker.search[0] != '\0';
    ImGui::Dummy(ImVec2(0.0f, EditorStyle::px(EditorStyle::TIGHT)));

    // ImGui's keyboard navigation would move a second highlight through the panes.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const float railWidth = EditorStyle::px(PICKER_RAIL_WIDTH);
    moved = drawPickerSections(picker, ImVec2(railWidth, height), searching) || moved;
    listShown(picker);
    const bool stepped = stepPickerHot(picker, keys, moved);
    const bool entered = ImGui::IsKeyPressed(ImGuiKey_Enter)
        || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
    const PickerItem* picked = nullptr;
    if (keys && picker.hot >= 0 && entered) picked = &picker.items[static_cast<size_t>(picker.hot)];

    ImGui::SameLine();
    const float paneWidth = width - railWidth - ImGui::GetStyle().ItemSpacing.x;
    if (const PickerItem* clicked = drawPickerItems(picker, ImVec2(paneWidth, height), searching, stepped)) {
        picked = clicked;
    }
    ImGui::PopItemFlag();

    ImGui::Separator();
    const float left = ImGui::GetCursorPosX();
    pickerKey("Enter", enter);
    ImGui::SameLine(left + width - pickerKeyWidth("Esc", "closes"));
    pickerKey("Esc", "closes");

    if (picked) ImGui::CloseCurrentPopup();
    return picked;
}

namespace {

constexpr float RAIL_GAP = 20.0f;  ///< Between a rail and what stands beside it, in design pixels.

} // namespace

bool rowPill(const char* id, float width, bool selected, float height) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float reach = ImGui::GetContentRegionAvail().x;

    // ImGui's own highlight has square corners. A rounded one is drawn below.
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_Header, EditorStyle::CLEAR);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, EditorStyle::CLEAR);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, EditorStyle::CLEAR);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, 0.0f));
    // A row can have buttons of its own, such as the Hierarchy's eye and lock.
    const ImGuiSelectableFlags flags = ImGuiSelectableFlags_SpanAvailWidth
        | ImGuiSelectableFlags_AllowOverlap;
    const bool clicked = ImGui::Selectable("##row", selected, flags, ImVec2(width, height));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    ImGui::PopID();

    // ImGui's item rectangle is larger than the row, and reaches past the window's clip on both sides.
    if (selected || ImGui::IsItemHovered()) {
        const ImVec4& hover = ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered);
        const ImVec4& tint  = selected ? EditorStyle::ACCENT_TINT : hover;
        const float   round = EditorStyle::px(EditorStyle::RADIUS_FIELD);
        const ImVec2  end(at.x + reach, at.y + height);
        ImGui::GetWindowDrawList()->AddRectFilled(at, end, ImGui::GetColorU32(tint), round);
    }
    return clicked;
}

ListRowResult listRow(const ListRow& row) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float side   = ImGui::GetFontSize();
    const float gap    = EditorStyle::px(EditorStyle::TIGHT);
    const float indent = static_cast<float>(row.depth) * style.IndentSpacing;
    const float left   = EditorStyle::px(EditorStyle::PAD) + indent;
    const float textX  = left + (side + gap) * 2.0f;

    const float words   = ImGui::CalcTextSize(row.label).x + style.FramePadding.x;
    const float tall    = EditorStyle::px(EditorStyle::LIST_ROW);
    const bool  clicked = rowPill(row.id, textX + words, row.selected, tall);

    ListRowResult result;
    const float chevronMin = at.x + left;
    const float pointerX   = ImGui::GetIO().MouseClickedPos[ImGuiMouseButton_Left].x;
    const bool  onChevron  = row.hasChildren && pointerX >= chevronMin && pointerX < chevronMin + side + gap;
    result.toggled = clicked && onChevron;
    result.clicked = clicked && !onChevron;

    ImDrawList* dl   = ImGui::GetWindowDrawList();
    const float midY = at.y + EditorStyle::px(EditorStyle::LIST_ROW) * 0.5f;
    if (row.hasChildren) {
        const EditorIcon chevron = row.open ? EditorIcon::ChevronDown : EditorIcon::ChevronRight;
        const ImVec2     center(chevronMin + side * 0.5f, midY);
        drawEditorIcon(dl, chevron, center, side * 0.30f, ImGui::GetColorU32(ImGuiCol_TextDisabled));
    }
    const ImVec2 iconCenter(at.x + left + side + gap + side * 0.5f, midY);
    const ImU32 ink     = ImGui::GetColorU32(row.selected ? EditorStyle::TEXT : EditorStyle::TEXT_NAME);
    const ImU32 glyph   = ImGui::GetColorU32(row.selected ? EditorStyle::TEXT : EditorStyle::TEXT_LABEL);
    const ImU32 iconInk = row.linked ? ImGui::GetColorU32(EditorStyle::ACCENT) : glyph;
    drawEditorIcon(dl, row.icon, iconCenter, side * 0.42f, iconInk);
    dl->AddText(ImVec2(at.x + textX, midY - ImGui::GetTextLineHeight() * 0.5f), ink, row.label);
    return result;
}

void beginRail(const char* id) {
    // NavFlattened lets a window open with the focus on one of the rail's rows (ImGui::SetItemDefaultFocus).
    ImGui::BeginChild(
        id,
        ImVec2(EditorStyle::px(EditorStyle::RAIL_WIDTH), 0.0f),
        ImGuiChildFlags_NavFlattened
    );
}

void endRail() {
    ImGui::EndChild();
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const float  gap = EditorStyle::px(RAIL_GAP);
    const float  x   = std::floor(max.x + gap * 0.5f);
    const ImU32  ink = ImGui::GetColorU32(EditorStyle::HAIRLINE);
    ImGui::GetWindowDrawList()->AddLine(ImVec2(x, min.y), ImVec2(x, max.y), ink);
    ImGui::SameLine(0.0f, gap);
}

bool railRow(EditorIcon icon, const char* label, bool selected, const char* count) {
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const float  reach = ImGui::GetContentRegionAvail().x;
    const float  side  = ImGui::GetFontSize();
    const float  left  = EditorStyle::px(EditorStyle::PAD);
    const float  textX = left + side + EditorStyle::px(EditorStyle::TIGHT);
    const float  words = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x;

    const bool clicked = rowPill(label, textX + words, selected, EditorStyle::px(EditorStyle::LIST_ROW));

    ImDrawList* dl    = ImGui::GetWindowDrawList();
    const float midY  = at.y + EditorStyle::px(EditorStyle::LIST_ROW) * 0.5f;
    const ImU32 ink   = ImGui::GetColorU32(selected ? EditorStyle::TEXT : EditorStyle::TEXT_NAME);
    const ImU32 glyph = ImGui::GetColorU32(selected ? EditorStyle::TEXT : EditorStyle::TEXT_LABEL);
    drawEditorIcon(dl, icon, ImVec2(at.x + left + side * 0.5f, midY), side * 0.42f, glyph);
    dl->AddText(ImVec2(at.x + textX, midY - ImGui::GetTextLineHeight() * 0.5f), ink, label);
    if (count) {
        EditorStyle::pushCaptionFont();
        const ImVec2 size = ImGui::CalcTextSize(count);
        const ImVec2 countAt(at.x + reach - left - size.x, midY - size.y * 0.5f);
        const ImVec4& faint = selected ? EditorStyle::TEXT_LABEL : EditorStyle::TEXT_SECONDARY;
        dl->AddText(countAt, ImGui::GetColorU32(faint), count);
        ImGui::PopFont();
    }
    return clicked;
}

} // namespace Vkm::Engine

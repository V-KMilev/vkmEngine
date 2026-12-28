#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

#include "ui/style/editor_icons.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

/**
 * @brief Whether @p text contains @p filter, ignoring case.
 *
 * @param text   The text to search in.
 * @param filter An empty one is found in everything.
 * @return Whether it was found.
 */
bool matchesFilter(std::string_view text, std::string_view filter);

/// Draw the line that a list shows when its search finds nothing.
void nothingMatches();

/// One row of a searchCombo's list.
struct ComboRow {
    std::string label;
    bool        selected = false;
    bool        dim      = false;    ///< Draws the label in the secondary text color, for an entry that is not loaded.
    int         indent   = 0;        ///< Levels, as in a tree. Ignored while a search is typed.
    const char* tip      = nullptr;
};

/**
 * @brief Draw the list of an open combo.
 *
 * A long one gets a search field.
 *
 * @param rows In the order to show them.
 * @return The index of the row picked this frame, or -1.
 */
int searchComboRows(const std::vector<ComboRow>& rows);

/**
 * @brief Begin a combo for searchCombo, as beginCombo does.
 *
 * Its list can be wider than a narrow field.
 *
 * @return Whether the list is open.
 */
bool beginSearchCombo(const char* id, const char* preview, EditorIcon glyph, MixedParts mixed);

/**
 * @brief Draw a combo whose rows are built only while it is open.
 *
 * A long list has a search field.
 *
 * @param id      The combo's ImGui id.
 * @param preview Shown while the combo is closed.
 * @param rows    Returns the list's rows.
 * @param glyph   At the left of the preview, or None.
 * @param mixed   Not 0 when the selection's values differ. The caller should then count a pick of the current row as a change.
 * @return The index of the row picked this frame, or -1.
 */
template <typename ListRows>
int searchCombo(
    const char* id,
    const char* preview,
    ListRows&& rows,
    EditorIcon glyph = EditorIcon::None,
    MixedParts mixed = 0
) {
    if (!beginSearchCombo(id, preview, glyph, mixed)) return -1;
    const int picked = searchComboRows(rows());
    ImGui::EndCombo();
    return picked;
}

/// One thing that a sectionedPicker offers.
struct PickerItem {
    std::string label;        ///< A search looks in it too.
    EditorIcon  icon    = EditorIcon::None;
    int         section = 0;  ///< An index into SectionedPicker::sections.
    int         what    = 0;  ///< For the caller: what to do on a pick.
    std::string key;          ///< For the caller: which thing this is, when several items share one @ref what.
    const char* tip     = nullptr;
};

/// The state of a sectionedPicker while it is open.
struct SectionedPicker {
    static constexpr int ALL = -1;  ///< The value of @ref section that lists every section.

    std::vector<const char*> sections;          ///< The headings, in order. A section without items is not shown.
    std::vector<PickerItem>  items;             ///< Each section lists its own in this order.
    std::vector<int>         recent;            ///< Indexes into @ref items. They stand above all the sections.
    std::vector<int>         shown;             ///< The items listed this frame, as indexes into @ref items.
    char                     search[48] = {};
    int                      section    = ALL;  ///< The index of the section listed, or ALL.
    int                      hot        = -1;   ///< The index of the item that Enter picks. -1 while nothing is listed.
};

/**
 * @brief Draw a sectionedPicker with the items @p picker already holds.
 *
 * Call sectionedPicker instead, which also fills them.
 *
 * @return The item picked this frame, or null.
 */
const PickerItem* drawSectionedPicker(SectionedPicker& picker, const char* hint, const char* enter);

/**
 * @brief Draw the picker that Create and Add Component open: a search field, the sections, and the items of the chosen one.
 *
 * A pick closes the popup or menu that it is in.
 *
 * @param picker Its state, which the caller keeps.
 * @param hint   Shown in the search field while it is empty.
 * @param enter  What Enter does, for the footer, such as "creates it where the view looks".
 * @param gather Fills an empty @p picker. Called once, when the popup appears.
 * @return The item picked this frame, or null.
 */
template <typename Gather>
const PickerItem* sectionedPicker(
    SectionedPicker& picker,
    const char* hint,
    const char* enter,
    Gather&& gather
) {
    if (ImGui::IsWindowAppearing()) {
        picker = SectionedPicker{};
        gather(picker);
    }
    return drawSectionedPicker(picker, hint, enter);
}

/// What a click on a list row did.
struct ListRowResult {
    bool clicked = false;
    bool toggled = false;  ///< The row's chevron was clicked.
};

/**
 * @brief Draw the clickable base of a list's row, with its highlight.
 *
 * The caller draws the content over it.
 *
 * @param id       Unique among the window's rows.
 * @param width    Of the row's content. The row itself reaches to the window's right end.
 * @param selected Whether the row is selected.
 * @param height   In screen pixels.
 * @return Whether the row was clicked. It is ImGui's last item when this returns.
 */
bool rowPill(const char* id, float width, bool selected, float height);

/// What one row of a list shows.
struct ListRow {
    const char* id;                   ///< Unique among the window's rows.
    EditorIcon  icon;
    const char* label;
    bool        selected    = false;
    int         depth       = 0;      ///< Levels to indent the row.
    bool        hasChildren = false;  ///< Whether the row has a chevron.
    bool        open        = false;  ///< Which way the chevron points.
    bool        linked      = false;  ///< Whether the row belongs to a prefab. Its icon is then in the accent color.
    bool        added       = false;  ///< Whether it was added to one instance of a prefab alone. Its icon then has a plus.
};

/**
 * @brief Draw one row of a list: a chevron when it has children, its icon and its label.
 *
 * The whole row is one ImGui item, and the last one when this returns.
 *
 * @param row What the row shows.
 * @return What was clicked. A click on the chevron does not select the row.
 */
ListRowResult listRow(const ListRow& row);

/**
 * @brief Begin a rail: a narrow column at a window's left that picks what the rest of the window shows.
 *
 * Fill it with railRow.
 *
 * @param id     The id of the rail's child window.
 * @param height In screen pixels, or 0 for the rest of the window's height.
 */
void beginRail(const char* id, float height = 0.0f);

/**
 * @brief End the rail.
 *
 * What is drawn next stands beside it.
 */
void endRail();

/**
 * @brief Draw one row of a rail: an icon, a name and, when given, a count at the right end.
 *
 * @param icon     The row's icon, or None, which leaves no room for one.
 * @param label    The name, which is also the row's id in the rail.
 * @param selected Whether this row's content is the one shown.
 * @param count    A short text in the hint color, or null for none.
 * @param height   In screen pixels, or 0 for the height of a list's row.
 * @return Whether the row was clicked.
 */
bool railRow(
    EditorIcon icon,
    const char* label,
    bool selected,
    const char* count = nullptr,
    float height = 0.0f
);

/**
 * @brief Draw a list that a person edits, one entry after another, and take out the entry whose row asks for it.
 *
 * @param list    Its entries stay where they are until all are drawn.
 * @param drawRow Draws the entry at the index it gets, and returns whether to take that entry out.
 * @return Whether an entry was taken out.
 */
template <typename Entry, typename DrawRow>
bool drawEntries(std::vector<Entry>& list, DrawRow&& drawRow) {
    size_t removed = list.size();
    for (size_t i = 0; i < list.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (drawRow(i)) removed = i;
        ImGui::PopID();
    }
    if (removed == list.size()) return false;
    list.erase(list.begin() + static_cast<std::ptrdiff_t>(removed));
    return true;
}

} // namespace Vkm::Engine

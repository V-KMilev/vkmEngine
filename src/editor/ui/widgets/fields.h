#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <imgui.h>

#include "base/reflect/enum_names.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"

namespace Vkm::Engine {

inline constexpr const char* MIXED_DASH = "\xe2\x80\x94";  ///< An em dash, shown for a value that differs across the selection.

/**
 * @brief Which parts of a widget's value differ across the selection.
 *
 * Bit i stands for part i, such as a vector's component.
 *
 * A marked widget also reports an edit that leaves the active entity's value as it was, because the others still have to take it.
 */
using MixedParts = uint32_t;

/**
 * @brief Which parts of a widget's value were edited this frame, in the bits of MixedParts.
 *
 * A widget that edits its value as one returns a bool, which stands for every part.
 */
struct EditedParts {
    uint32_t bits = 0;

    EditedParts(bool all) : bits(all ? ~uint32_t{0} : 0) {}

    explicit operator bool() const { return bits != 0; }
};

/**
 * @brief Draw a field that holds only the dash of a differing value.
 *
 * It is ImGui's last item.
 *
 * @param id   Unique in the window.
 * @param size The size of the picture it replaces.
 * @return Whether it was clicked.
 */
bool mixedField(const char* id, const ImVec2& size);

inline constexpr ImGuiSliderFlags PROP_CLAMP = ImGuiSliderFlags_ClampOnInput;  ///< Not AlwaysClamp, which would clamp to 0 when both limits are 0.

/**
 * @brief How a number widget shows and edits its value.
 *
 * @tparam T The value's type: float or int.
 */
template <typename T>
struct FieldSpec {
    const char*      label  = "##v";       ///< Also the id. One that starts with "##" is not shown.
    T                lo     = T{};         ///< Equal limits mean no limits.
    T                hi     = T{};
    float            step   = 0.0f;        ///< How far the value moves for one pixel of drag. A slider ignores it.
    const char*      format = nullptr;     ///< A printf format, or null for the type's default ("%.3f", "%d").
    const char*      tip    = nullptr;     ///< Shown by a property row only. Null for none.
    ImGuiSliderFlags flags  = PROP_CLAMP;
};

/**
 * @brief Draw the three fields of a vector, each marked by its axis's letter.
 *
 * @param values The three numbers, edited in place.
 * @param spec   For every field.
 * @param mixed  Bit i marks axis i as differing.
 * @return The axes that were edited this frame.
 */
EditedParts vec3Fields(float* values, const FieldSpec<float>& spec, MixedParts mixed = 0);

/// What the numbers of a color stand for.
enum class ColorOf : uint8_t {
    Light,   ///< Linear light, as a lamp or a material has it. The frame is encoded for the screen (sRGB) after it is lit.
    Screen,  ///< What the screen shows, as the game's UI has it.
};

/**
 * @brief The color on the screen of a swatch of @p rgb.
 *
 * One brighter than 1 is scaled down, so that it shows its hue and not white.
 *
 * @param rgb   Its three numbers.
 * @param alpha Taken as it is.
 * @param of    What the numbers stand for.
 */
ImVec4 swatchColor(const float* rgb, float alpha, ColorOf of);

/**
 * @brief Draw a swatch and the color's hex code.
 *
 * A click on the swatch opens a picker. Everything shows and takes the color as the screen has it, except the picker's R, G and B, which are the numbers of @p rgba.
 *
 * A color brighter than 1 has no hex code.
 *
 * @param id       The ImGui id.
 * @param rgba     Edited in place. An edit keeps every channel at 0 or more, and alpha at 1 or less.
 * @param channels 3, or 4 with alpha.
 * @param of       What the numbers of @p rgba stand for.
 * @param mixed    Bit i marks channel i as differing.
 * @return The channels that were edited this frame. A pick, a hex code and a drop give red, green and blue together.
 */
EditedParts colorField(const char* id, float* rgba, int channels, ColorOf of, MixedParts mixed = 0);

/**
 * @brief Draw a row of equal fields for numbers that are not X, Y and Z.
 *
 * @param values Edited in place.
 * @param count  4 at most.
 * @param spec   For every field.
 * @param mixed  Bit i marks field i as differing.
 * @return The fields that were edited this frame.
 */
EditedParts floatFields(float* values, int count, const FieldSpec<float>& spec, MixedParts mixed = 0);

/**
 * @brief Draw a property's label in the label column, and make the next item fill the rest of the row.
 *
 * The tooltip of a label that is too long for the column begins with the whole of it.
 *
 * @param label The text.
 * @param tip   The label's tooltip, or null.
 * @param ink   Pass another color to mark the row.
 */
void drawPropertyLabel(
    const char* label,
    const char* tip = nullptr,
    const ImVec4& ink = EditorStyle::TEXT_LABEL
);

/**
 * @brief Draw a property row: a label, a control that fills the rest of the row, and the tooltip over both.
 *
 * @tparam Widget A callable taking nothing and returning bool.
 * @param label   Also the control's id scope, so the control can be "##v" in every row.
 * @param tooltip Null for none.
 * @param widget  Draws the control and returns whether it was edited.
 * @return What @p widget returned.
 */
template <typename Widget>
inline bool propRow(const char* label, const char* tooltip, Widget&& widget) {
    drawPropertyLabel(label, tooltip);
    ImGui::PushID(label);
    const bool changed = widget();
    if (tooltip) itemTip("%s", tooltip);
    ImGui::PopID();
    return changed;
}

/**
 * @brief Draw a row that only shows something.
 *
 * A value too long for the row is cut in its middle, and its tooltip shows it whole.
 *
 * @param label The text at the left.
 * @param value The text at the right.
 */
void factRow(const char* label, const char* value);

/**
 * @brief Draw a slider.
 *
 * Ctrl+click turns it into a text field.
 *
 * @param v     Changed while the slider is dragged.
 * @param spec  Its limits are the ends of the track.
 * @param mixed Not 0 when the selection's values differ.
 * @return Whether the value changed this frame.
 */
bool sliderFloat(float* v, const FieldSpec<float>& spec, MixedParts mixed = 0);

/// Draw a slider as sliderFloat does, for an int.
bool sliderInt(int* v, const FieldSpec<int>& spec, MixedParts mixed = 0);

/**
 * @brief The number to show for @p v: 0 where @p format would write it as "-0.00", else @p v.
 *
 * Every field shows its number so.
 *
 * @param v      The number held.
 * @param format A printf format for one number.
 */
float plainZero(float v, const char* format);

/**
 * @brief A number's change for one pixel of drag: a hundredth of it, and no less than @p least.
 *
 * @param magnitude The number, or the largest of those shown together.
 * @param least     For a small number: the smallest change that its format shows.
 * @return The step of a FieldSpec.
 */
float dragSpeed(float magnitude, float least);

/**
 * @brief Draw a number field that is changed by dragging it.
 *
 * Ctrl+click or a double click turns it into a text field.
 *
 * @param v     Changed while the field is dragged or typed into.
 * @param spec  The id, the limits, the step and the format.
 * @param mixed Not 0 when the selection's values differ.
 * @return Whether the value changed this frame.
 */
bool dragFloat(float* v, const FieldSpec<float>& spec, MixedParts mixed = 0);

/// Draw a number field as dragFloat does, for an int.
bool dragInt(int* v, const FieldSpec<int>& spec, MixedParts mixed = 0);

/**
 * @brief Draw a thin slider with a round knob and no number.
 *
 * @param id    The ImGui id.
 * @param value Changed by a click or a drag on the track.
 * @param lo    The value at the track's left end.
 * @param hi    The value at the track's right end.
 * @param width The slider's width, in screen pixels.
 * @return Whether the value changed this frame.
 */
bool trackSlider(const char* id, float* value, float lo, float hi, float width);

/**
 * @brief Draw a slider over a clip's length that shows the time and the length.
 *
 * @param id       The ImGui id.
 * @param time     In seconds.
 * @param duration In seconds.
 * @param width    In screen pixels, or -1 to fill the row.
 * @return Whether the value changed this frame.
 */
bool playhead(const char* id, float& time, float duration, float width = -1.0f);

/// How wide a beginCombo that shows @p preview has to be to say all of it, in screen pixels.
float comboWidth(const char* preview);

/**
 * @brief Begin a combo.
 *
 * When this returns true, draw the list and then call ImGui::EndCombo.
 *
 * @param id      The combo's ImGui id.
 * @param preview Shown while the combo is closed, cut in its middle when it does not fit.
 * @param glyph   At the left of the preview, or None.
 * @param mixed   Not 0 when the selection's values differ.
 * @return Whether the list is open.
 */
bool beginCombo(
    const char* id,
    const char* preview,
    EditorIcon glyph = EditorIcon::None,
    MixedParts mixed = 0
);

/**
 * @brief Begin a submenu inside a menu.
 *
 * When it returns true, end it with ImGui::EndMenu.
 *
 * @param label   The text, which is also the id. What follows "##" is the id alone.
 * @param enabled Whether the submenu can be opened.
 * @return Whether the submenu is open.
 */
bool beginSubmenu(const char* label, bool enabled = true);

/**
 * @brief Draw a combo that picks one of a list of labels.
 *
 * @param id     The combo's ImGui id.
 * @param index  The current label, changed by a pick.
 * @param labels In the order the list shows them.
 * @param count  The number of labels.
 * @param mixed  Not 0 when the selection's indexes differ.
 * @return Whether a pick changed the index. With @p mixed set, any pick counts.
 */
bool comboList(const char* id, int* index, const char* const* labels, int count, MixedParts mixed = 0);

/// Whether @p name is one of @p names.
bool isAmong(const std::string& name, const std::vector<std::string>& names);

/**
 * @brief Draw a combo that picks one of @p names, or none.
 *
 * @param id    The combo's ImGui id.
 * @param name  The picked name, empty for none. A name that is not among @p names is listed too, so it stays in view.
 * @param names In the order the list shows them, after @p none.
 * @param none  The label of an empty name, which says what an empty name means.
 * @param mixed Not 0 when the selection's names differ.
 * @return Whether a pick changed the name. With @p mixed set, any pick counts.
 */
bool nameCombo(
    const char* id,
    std::string& name,
    const std::vector<std::string>& names,
    const char* none,
    MixedParts mixed = 0
);

/// @p spec with a hidden label.
template <typename T>
FieldSpec<T> unlabeled(FieldSpec<T> spec) {
    spec.label = "##v";
    return spec;
}

/// Draw a property row with a sliderFloat.
inline bool propSlider(float* v, const FieldSpec<float>& spec) {
    return propRow(spec.label, spec.tip, [&] { return sliderFloat(v, unlabeled(spec)); });
}

/// Draw a property row with a sliderInt.
inline bool propSliderInt(int* v, const FieldSpec<int>& spec) {
    return propRow(spec.label, spec.tip, [&] { return sliderInt(v, unlabeled(spec)); });
}

/// Draw a property row with a dragFloat.
inline bool propDrag(float* v, const FieldSpec<float>& spec) {
    return propRow(spec.label, spec.tip, [&] { return dragFloat(v, unlabeled(spec)); });
}

/**
 * @brief Draw a checkbox, with its label at its right.
 *
 * @param label The text, which is also the id. One that starts with "##" is not shown.
 * @param on    Changed by a click on the box or on the label.
 * @param mixed Not 0 when the selection's boxes differ. A click then turns them all on.
 * @return Whether it was clicked this frame.
 */
bool checkbox(const char* label, bool* on, MixedParts mixed = 0);

inline bool propCheckbox(const char* label, bool* v, const char* tooltip = nullptr) {
    return propRow(label, tooltip, [&] { return checkbox("##v", v); });
}

/**
 * @brief Draw a property row with a comboList.
 *
 * @param label   The row's label.
 * @param labels  In the order the list shows them.
 * @param count   The number of labels.
 * @param index   The current choice, changed by a pick.
 * @param tooltip Null for none.
 * @return Whether the index changed this frame.
 */
inline bool propIndexCombo(
    const char* label,
    const char* const* labels,
    int count,
    int* index,
    const char* tooltip = nullptr
) {
    return propRow(label, tooltip, [&] { return comboList("##v", index, labels, count); });
}

/**
 * @brief Draw a combo that picks one value from a fixed table.
 *
 * A current value that is not in the table shows as "?".
 *
 * @tparam N     The length of both arrays.
 * @param id     The combo's ImGui id.
 * @param labels The label of each value.
 * @param values The value that each label stands for.
 * @param v      Changed by a pick.
 * @return Whether the value changed this frame.
 */
template <size_t N>
bool valueCombo(const char* id, const char* const (&labels)[N], const uint32_t (&values)[N], uint32_t* v) {
    const int count = static_cast<int>(N);
    int idx = -1;
    for (int i = 0; i < count; ++i) {
        if (values[i] == *v) idx = i;
    }
    if (!comboList(id, &idx, labels, count)) return false;
    *v = values[idx];
    return true;
}

/**
 * @brief Draw a comboList of an enum's values, each in words (fieldLabel).
 *
 * @param id    A unique ImGui id.
 * @param index The current value, changed by a pick.
 * @param names The values' names, in their order.
 * @param count The number of names.
 * @param mixed As in comboList.
 * @return Whether the index changed this frame.
 */
bool enumList(const char* id, int* index, const char* const* names, int count, MixedParts mixed = 0);

/**
 * @brief Draw a combo that picks a value of an enum, by the names of its VKM_ENUM_NAMES.
 *
 * @tparam E The enum.
 * @param id    A unique ImGui id.
 * @param value Changed by a pick.
 * @param mixed As in comboList.
 * @return Whether a pick changed it.
 */
template <typename E>
bool drawEnumCombo(const char* id, E& value, MixedParts mixed = 0) {
    using Names = Reflect::EnumNames<E>;
    int idx = static_cast<int>(value);
    ImGui::SetNextItemWidth(-1);
    if (enumList(id, &idx, Names::values, static_cast<int>(Names::count), mixed)) {
        value = static_cast<E>(idx);
        return true;
    }
    return false;
}

/**
 * @brief Draw a search field.
 *
 * Escape empties it, and Ctrl+F moves the keyboard to it while its window has the focus. It is ImGui's last item.
 *
 * @param id    Unique in the window.
 * @param buf   The search text.
 * @param size  The size of @p buf, terminator included.
 * @param width In screen pixels. A negative width leaves that much room at the row's right end.
 * @param hint  Shown while the field is empty.
 * @return Whether the search text changed.
 */
bool searchField(const char* id, char* buf, size_t size, float width, const char* hint = "Search");

/**
 * @brief Draw the search field above the rows of an open combo's list.
 *
 * It is empty and takes the keyboard when the list opens. An Escape empties it, and the next one closes the list.
 *
 * @param shown False draws no field, and the list is not narrowed.
 * @return The search text, for matchesFilter().
 */
const char* listSearch(bool shown = true);

} // namespace Vkm::Engine

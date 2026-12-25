#include "ui/widgets/fields.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "vkm_log/assert.h"

#include "base/math/axes.h"
#include "base/utf8.h"
#include "ui/field_label.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

template <typename T>
constexpr ImGuiDataType dataType() {
    if constexpr (std::is_same_v<T, float>) {
        return ImGuiDataType_Float;
    } else if constexpr (std::is_same_v<T, int>) {
        return ImGuiDataType_S32;
    } else {
        static_assert(std::is_same_v<T, float>, "the editor's numbers are floats and ints");
        return ImGuiDataType_Float;
    }
}

template <typename T>
const char* formatOf(const FieldSpec<T>& spec) {
    return spec.format ? spec.format : ImGui::DataTypeGetInfo(dataType<T>())->PrintFmt;
}

// From 0 to 1, as ImGui places a click.
template <typename T>
float sliderShare(T v, T lo, T hi, ImGuiSliderFlags flags) {
    const double value = v;
    const double low   = lo;
    const double high  = hi;
    if (high == low) return 0.0f;
    double share = (value - low) / (high - low);
    if ((flags & ImGuiSliderFlags_Logarithmic) && low > 0.0 && high > 0.0 && value > 0.0)
        share = std::log(value / low) / std::log(high / low);
    return static_cast<float>(std::clamp(share, 0.0, 1.0));
}

// Returns the x where it starts.
float fieldText(const char* text, const char* end) {
    const ImVec2 min  = ImGui::GetItemRectMin();
    const ImVec2 max  = ImGui::GetItemRectMax();
    const float  pad  = ImGui::GetStyle().FramePadding.x;
    const ImVec2 size = ImGui::CalcTextSize(text, end);
    ImGui::RenderTextClipped(
        ImVec2(min.x + pad, min.y),
        ImVec2(max.x - pad, max.y),
        text,
        end,
        &size,
        ImVec2(1.0f, 0.5f)
    );
    return max.x - pad - size.x;
}

template <typename T>
float fieldValue(T v, const char* format) {
    if constexpr (std::is_same_v<T, float>) v = plainZero(v, format);
    char text[64];
    const char* end = text + ImGui::DataTypeFormatString(text, IM_ARRAYSIZE(text), dataType<T>(), &v, format);
    return fieldText(text, end);
}

// ImGui reads a typed "nan" or "inf" as a number: @p v goes back to @p was. In a selection that differs, an unchanged number confirmed with Enter counts too.
template <typename T>
bool givenValue(T* v, T was, bool changed, bool mixed, bool typed) {
    if constexpr (std::is_floating_point_v<T>) {
        if (!std::isfinite(*v)) {
            *v = was;
            return false;
        }
    }
    if (changed || !mixed || !typed || ImGui::IsItemActive()) return changed;
    return ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
}

struct NumberDrawn {
    bool  changed   = false;
    float textStart = 0.0f;   ///< The x where the value's text starts, in screen pixels. It is the field's left edge while the value is not drawn.
};

template <typename T>
NumberDrawn numberField(T* v, const FieldSpec<T>& spec, MixedParts mixedParts) {
    // While the field is typed into, it is ImGui's own. Otherwise its centered value is hidden and drawn here at the right.
    const char* format = formatOf(spec);
    const char* id     = spec.label;
    const bool mixed = mixedParts != 0;
    const bool typed = ImGui::TempInputIsActive(ImGui::GetCurrentWindow()->GetID(id));
    T lo = spec.lo;
    T hi = spec.hi;
    const T was = *v;
    if (!typed) ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::CLEAR);
    const bool dragged = ImGui::DragScalar(id, dataType<T>(), v, spec.step, &lo, &hi, format, spec.flags);
    NumberDrawn drawn;
    drawn.changed = givenValue(v, was, dragged, mixed, typed);
    if (!typed) ImGui::PopStyleColor();
    if (typed || !ImGui::IsItemVisible()) {
        drawn.textStart = ImGui::GetItemRectMin().x;
    } else if (mixed && !ImGui::IsItemActive()) {
        drawn.textStart = fieldText(MIXED_DASH, nullptr);
    } else {
        drawn.textStart = fieldValue(*v, format);
    }
    return drawn;
}

// The left end is one flat color, because only that part can have the field's rounded corners.
void drawShare(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding, const ImVec4& tint) {
    const float span = EditorStyle::px(EditorStyle::WARM_SPAN);
    const float from = max.x - span;
    // From the tint to the warm color over the last `span` pixels.
    const auto colorAt = [&](float x) {
        const float t = std::clamp((x - from) / span, 0.0f, 1.0f);
        const float w = t * t;
        const ImVec4& warm = EditorStyle::ACCENT_WARM;
        return ImGui::GetColorU32(ImVec4(
            tint.x + (warm.x - tint.x) * w,
            tint.y + (warm.y - tint.y) * w,
            tint.z + (warm.z - tint.z) * w,
            tint.w + (warm.w - tint.w) * w
        ));
    };
    const float flat = std::min(std::max(from, std::ceil(min.x + rounding + 1.0f)), max.x);
    const float bend = std::max(flat, from + span * 0.5f);
    draw->AddRectFilled(min, ImVec2(flat, max.y), colorAt(flat), rounding, ImDrawFlags_RoundCornersLeft);
    for (const auto& [left, right] : {std::pair(flat, bend), std::pair(bend, max.x)}) {
        if (right <= left) continue;
        const ImU32 leftColor  = colorAt(left);
        const ImU32 rightColor = colorAt(right);
        draw->AddRectFilledMultiColor(
            ImVec2(left, min.y),
            ImVec2(right, max.y),
            leftColor,
            rightColor,
            rightColor,
            leftColor
        );
    }
}

} // namespace

bool mixedField(const char* id, const ImVec2& size) {
    const bool clicked   = ImGui::InvisibleButton(id, size);
    const ImVec2 min     = ImGui::GetItemRectMin();
    const ImVec2 max     = ImGui::GetItemRectMax();
    const ImGuiCol shade = ImGui::IsItemHovered() ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg;
    const ImVec2   text(min.x + ImGui::GetStyle().FramePadding.x, min.y);
    ImGui::RenderFrame(min, max, ImGui::GetColorU32(shade), true, ImGui::GetStyle().FrameRounding);
    ImGui::RenderTextClipped(text, max, MIXED_DASH, nullptr, nullptr, ImVec2(0.0f, 0.5f));
    return clicked;
}

namespace {

// Shares of the accent that fill a ranged number up to its value.
constexpr float SHARE_TINT     = 0.20f;
constexpr float SHARE_TINT_LIT = 0.28f;  ///< While the pointer is on it or it is dragged.

template <typename T>
float grabCenter(T v, T lo, T hi, ImGuiSliderFlags flags) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const float pad   = 2.0f;
    const float track = (max.x - min.x) - pad * 2.0f;
    float grab = style.GrabMinSize;
    if constexpr (std::is_same_v<T, int>) {
        const float steps = static_cast<float>(hi - lo);
        if (steps >= 0.0f) grab = std::max(track / (steps + 1.0f), style.GrabMinSize);
    }
    grab = std::min(grab, track);
    return min.x + pad + grab * 0.5f + sliderShare(v, lo, hi, flags) * (track - grab);
}

template <typename T>
void drawSliderShare(T v, T lo, T hi, const char* format, ImGuiSliderFlags flags) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const bool lit = ImGui::IsItemActive() || ImGui::IsItemHovered();
    const float inset = style.FrameBorderSize;
    const float end   = std::round(grabCenter(v, lo, hi, flags));
    const ImVec2 shareMin(min.x + inset, min.y + inset);
    const ImVec2 shareMax(end, max.y - inset);
    ImDrawList*  draw  = ImGui::GetWindowDrawList();
    const ImVec4 tint  = EditorStyle::faded(EditorStyle::ACCENT, lit ? SHARE_TINT_LIT : SHARE_TINT);
    drawShare(draw, shareMin, shareMax, style.FrameRounding - inset, tint);
    // A bright edge marks the end of the filled part, unless it would run into the number.
    const float textX = fieldValue(v, format);
    if (end < textX - EditorStyle::px(EditorStyle::TIGHT)) {
        const ImVec2 edgeMin(end - 1.0f, shareMin.y);
        draw->AddRectFilled(edgeMin, shareMax, ImGui::GetColorU32(EditorStyle::ACCENT));
    }
}

template <typename T>
bool slider(T* v, const FieldSpec<T>& spec, MixedParts mixedParts) {
    const char* format = formatOf(spec);
    const char* id     = spec.label;
    const bool mixed = mixedParts != 0;
    T lo = spec.lo;
    T hi = spec.hi;
    if (ImGui::TempInputIsActive(ImGui::GetCurrentWindow()->GetID(id))) {
        const T was = *v;
        const bool changed = ImGui::SliderScalar(id, dataType<T>(), v, &lo, &hi, format, spec.flags);
        return givenValue(v, was, changed, mixed, true);
    }
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, EditorStyle::CLEAR);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, EditorStyle::CLEAR);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::CLEAR);
    const bool changed = ImGui::SliderScalar(id, dataType<T>(), v, &lo, &hi, format, spec.flags);
    ImGui::PopStyleColor(3);
    if (!ImGui::IsItemVisible()) return changed;
    if (mixed && !ImGui::IsItemActive()) {
        fieldText(MIXED_DASH, nullptr);
    } else {
        drawSliderShare(*v, lo, hi, format, spec.flags);
    }
    return changed;
}

} // namespace

bool sliderFloat(float* v, const FieldSpec<float>& spec, MixedParts mixed) {
    return slider(v, spec, mixed);
}

bool sliderInt(int* v, const FieldSpec<int>& spec, MixedParts mixed) {
    return slider(v, spec, mixed);
}

float plainZero(float v, const char* format) {
    if (!std::signbit(v)) return v;
    char text[64];
    const char* number = ImParseFormatFindStart(format);
    ImGui::DataTypeFormatString(text, IM_ARRAYSIZE(text), ImGuiDataType_Float, &v, number);
    return std::strtod(text, nullptr) == 0.0 ? 0.0f : v;
}

float dragSpeed(float magnitude, float least) {
    return std::max(std::abs(magnitude) * 0.01f, least);
}

bool dragFloat(float* v, const FieldSpec<float>& spec, MixedParts mixed) {
    return numberField(v, spec, mixed).changed;
}

bool dragInt(int* v, const FieldSpec<int>& spec, MixedParts mixed) {
    return numberField(v, spec, mixed).changed;
}

namespace {

constexpr float KNOB_RADIUS = 6.0f;  ///< In design pixels.

} // namespace

bool trackSlider(const char* id, float* value, float lo, float hi, float width) {
    const float  height = ImGui::GetFrameHeight();
    const ImVec2 at     = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(width, height));

    // The track ends one knob radius inside the item, so that the knob stays inside it.
    const float knob = EditorStyle::px(KNOB_RADIUS);
    const float from = at.x + knob;
    const float span = std::max(width - 2.0f * knob, 1.0f);
    bool changed     = false;
    if (ImGui::IsItemActive() && hi > lo) {
        const float share = std::clamp((ImGui::GetIO().MousePos.x - from) / span, 0.0f, 1.0f);
        const float now   = lo + share * (hi - lo);
        changed = now != *value;
        *value  = now;
    }

    const float share = hi > lo ? std::clamp((*value - lo) / (hi - lo), 0.0f, 1.0f) : 0.0f;
    const float midY  = std::round(at.y + height * 0.5f);
    const float half  = EditorStyle::px(EditorStyle::TIGHT) * 0.5f;
    const float x     = std::round(from + share * span);
    ImDrawList* dl    = ImGui::GetWindowDrawList();
    const ImVec2 trackMin(from, midY - half);
    const ImVec2 trackMax(from + span, midY + half);
    dl->AddRectFilled(trackMin, trackMax, ImGui::GetColorU32(EditorStyle::FIELD), half);
    dl->AddRectFilled(trackMin, ImVec2(x, trackMax.y), ImGui::GetColorU32(EditorStyle::ACCENT), half);
    dl->AddCircleFilled(ImVec2(x, midY), knob, ImGui::GetColorU32(EditorStyle::TEXT));
    return changed;
}

bool playhead(const char* id, float& time, float duration, float width) {
    char format[32];
    std::snprintf(format, sizeof(format), "%%.2f / %.2f s", static_cast<double>(duration));
    ImGui::SetNextItemWidth(width);
    return sliderFloat(&time, {id, 0.0f, duration, 0.0f, format});
}

bool beginCombo(const char* id, const char* preview, EditorIcon glyph, MixedParts mixed) {
    if (mixed != 0) preview = MIXED_DASH;
    // Read first, because an open popup becomes ImGui's current window.
    const ImVec2 min   = ImGui::GetCursorScreenPos();
    const float  width = ImGui::CalcItemWidth();
    ImDrawList*  dl    = ImGui::GetWindowDrawList();
    const bool   open  = ImGui::BeginCombo(id, "", ImGuiComboFlags_NoArrowButton);

    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 max(min.x + width, min.y + ImGui::GetFrameHeight());
    const float side     = ImGui::GetFontSize();
    const float midY     = (min.y + max.y) * 0.5f;
    const float chevronX = max.x - style.FramePadding.x - side * 0.5f;
    float textX = min.x + style.FramePadding.x;
    if (glyph != EditorIcon::None) {
        const ImU32 ink = ImGui::GetColorU32(EditorStyle::TEXT_LABEL);
        drawEditorIcon(dl, glyph, ImVec2(textX + side * 0.5f, midY), side * 0.42f, ink);
        textX += side + EditorStyle::px(EditorStyle::TIGHT);
    }
    const ImVec2 textMin(textX, min.y + style.FramePadding.y);
    const ImVec2 textMax(chevronX - side * 0.5f - style.ItemInnerSpacing.x, max.y);
    // This draws into the field's window, also while the popup is open.
    dl->PushClipRect(textMin, textMax, true);
    drawElided(dl, textMin, ImGui::GetColorU32(ImGuiCol_Text), preview, textMax.x - textMin.x);
    dl->PopClipRect();
    const ImU32 faint = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    drawEditorIcon(dl, EditorIcon::ChevronDown, ImVec2(chevronX, midY), side * 0.32f, faint);
    return open;
}

bool beginSubmenu(const char* label, bool enabled) {
    // ImGui draws its menu row with transparent text and arrow, and both are drawn here in the same places. An open submenu becomes the current window, so this needs the menu's own draw list.
    ImGuiWindow* menu = ImGui::GetCurrentWindow();
    ImDrawList*  dl   = menu->DrawList;
    const ImVec2 words(
        menu->DC.CursorPos.x + menu->DC.MenuColumns.OffsetLabel,
        menu->DC.CursorPos.y + menu->DC.CurrLineTextBaseOffset
    );
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::CLEAR);
    const bool open = ImGui::BeginMenu(label, enabled);
    ImGui::PopStyleColor();
    const ImVec2 min  = ImGui::GetItemRectMin();
    const ImVec2 max  = ImGui::GetItemRectMax();
    const float  side = ImGui::GetFontSize();
    const ImU32  text = ImGui::GetColorU32(ImGuiCol_Text, enabled ? 1.0f : ImGui::GetStyle().DisabledAlpha);
    const ImU32  ink  = ImGui::GetColorU32(ImGuiCol_TextDisabled, enabled ? 1.0f : 0.5f);
    const ImVec2 mark(max.x - side * 0.5f, (min.y + max.y) * 0.5f);
    dl->AddText(words, text, label, ImGui::FindRenderedTextEnd(label));
    drawEditorIcon(dl, EditorIcon::ChevronRight, mark, side * 0.32f, ink);
    return open;
}

namespace {

// Asks labelOf only for what it draws: the current value, and the others while the list is open.
template<typename LabelOf>
bool listCombo(const char* id, int* index, int count, MixedParts mixed, LabelOf&& labelOf) {
    const std::string preview = (*index >= 0 && *index < count) ? labelOf(*index) : "?";
    if (!beginCombo(id, preview.c_str(), EditorIcon::None, mixed)) return false;
    bool changed = false;
    for (int i = 0; i < count; ++i) {
        const bool selected = (i == *index);
        if (ImGui::Selectable(labelOf(i).c_str(), selected) && (mixed != 0 || !selected)) {
            *index  = i;
            changed = true;
        }
        if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
    return changed;
}

} // namespace

bool comboList(const char* id, int* index, const char* const* labels, int count, MixedParts mixed) {
    return listCombo(id, index, count, mixed, [&](int i) { return std::string(labels[i]); });
}

bool enumList(const char* id, int* index, const char* const* names, int count, MixedParts mixed) {
    return listCombo(id, index, count, mixed, [&](int i) { return fieldLabel(names[i]); });
}

bool isAmong(const std::string& name, const std::vector<std::string>& names) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

bool nameCombo(
    const char* id,
    std::string& name,
    const std::vector<std::string>& names,
    const char* none,
    MixedParts mixed
) {
    std::vector<const char*> labels = {none};
    for (const std::string& each : names) labels.push_back(each.c_str());
    if (!name.empty() && !isAmong(name, names)) labels.push_back(name.c_str());
    int index = 0;
    for (size_t at = 1; at < labels.size(); ++at) {
        if (name == labels[at]) index = static_cast<int>(at);
    }
    if (!comboList(id, &index, labels.data(), static_cast<int>(labels.size()), mixed)) return false;
    name = index == 0 ? std::string() : std::string(labels[static_cast<size_t>(index)]);
    return true;
}

namespace {

// In design pixels.
constexpr float CHECKBOX_SIDE   = 18.0f;
constexpr float CHECKBOX_RADIUS = 5.0f;

void drawTickedBox(ImDrawList* dl, ImVec2 min, float side, bool hovered) {
    const float unit = side / CHECKBOX_SIDE;
    const ImVec2 max(min.x + side, min.y + side);
    const ImVec2 tick[3] = {
        ImVec2(min.x + 4.5f * unit, min.y + 9.2f * unit),
        ImVec2(min.x + 7.8f * unit, min.y + 12.5f * unit),
        ImVec2(min.x + 13.6f * unit, min.y + 5.6f * unit),
    };
    const ImU32 fill = ImGui::GetColorU32(hovered ? EditorStyle::ACCENT_HOV : EditorStyle::ACCENT);
    dl->AddRectFilled(min, max, fill, EditorStyle::px(CHECKBOX_RADIUS));
    dl->AddPolyline(tick, 3, ImGui::GetColorU32(EditorStyle::ACCENT_INK), ImDrawFlags_None, 2.0f * unit);
}

void drawMixedDash(ImDrawList* dl, ImVec2 min, float side) {
    const float unit = side / CHECKBOX_SIDE;
    const ImVec2 max(min.x + side, min.y + side);
    const float midY = (min.y + max.y) * 0.5f;
    const ImVec2 from(min.x + 5.0f * unit, midY);
    const ImVec2 to(max.x - 5.0f * unit, midY);
    dl->AddLine(from, to, ImGui::GetColorU32(ImGuiCol_Text), 2.0f * unit);
}

} // namespace

bool checkbox(const char* label, bool* on, MixedParts mixedParts) {
    const bool   mixed  = mixedParts != 0;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;

    // As high as a field, so that the two line up in a row.
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiID id = window->GetID(label);
    const ImVec2 words = ImGui::CalcTextSize(label, nullptr, true);
    const float side  = EditorStyle::px(CHECKBOX_SIDE);
    const float width = side + (words.x > 0.0f ? style.ItemInnerSpacing.x + words.x : 0.0f);
    const ImVec2 at = window->DC.CursorPos;
    const ImRect  item(at, ImVec2(at.x + width, at.y + ImGui::GetFrameHeight()));
    ImGui::ItemSize(item, style.FramePadding.y);
    if (!ImGui::ItemAdd(item, id)) return false;

    bool hovered = false;
    bool pressed = false;
    const bool flipped = ImGui::ButtonBehavior(item, id, &hovered, &pressed);
    if (flipped) {
        *on = mixed || !*on;
        ImGui::MarkItemEdited(id);
    }

    const float top = at.y + std::floor((item.GetHeight() - side) * 0.5f);
    const ImVec2 min(at.x, top);
    const ImVec2 max(at.x + side, top + side);
    const float  round = EditorStyle::px(CHECKBOX_RADIUS);
    ImDrawList*  dl    = window->DrawList;
    ImGui::RenderNavCursor(item, id);
    if (*on && !mixed) {
        drawTickedBox(dl, min, side, hovered);
    } else {
        const ImGuiCol shade = pressed && hovered ? ImGuiCol_FrameBgActive
                             : hovered ? ImGuiCol_FrameBgHovered
                             : ImGuiCol_FrameBg;
        const ImU32 edge = ImGui::GetColorU32(EditorStyle::SWITCH_EDGE);
        dl->AddRectFilled(min, max, ImGui::GetColorU32(shade), round);
        dl->AddRect(min, max, edge, round, ImDrawFlags_None, style.FrameBorderSize);
        if (mixed) drawMixedDash(dl, min, side);
    }
    if (words.x > 0.0f) {
        ImGui::RenderText(ImVec2(max.x + style.ItemInnerSpacing.x, at.y + style.FramePadding.y), label);
    }
    return flipped;
}

namespace {

enum class Marks { None, Axes, Channels };

struct FieldsRow {
    FieldSpec<float> spec;
    MixedParts       mixed = 0;            ///< Bit i makes field i show a dash.
    Marks            marks = Marks::None;
};

EditedParts fieldsRow(float* values, int count, float rowWidth, const FieldsRow& row) {
    static constexpr int MOST = 4;
    static constexpr const char* AXES[3]     = {"X", "Y", "Z"};
    static constexpr const char* CHANNELS[4] = {"R", "G", "B", "A"};
    VKM_ASSERT(
        count <= MOST && (row.marks != Marks::Axes || count <= 3),
        "a row of %d fields, past %d or past 3 axes",
        count,
        MOST
    );
    const float gap   = EditorStyle::px(EditorStyle::TIGHT);
    const float gaps  = gap * static_cast<float>(count - 1);
    const float width = (rowWidth - gaps) / static_cast<float>(count);

    EditedParts edited = false;
    float lefts[MOST];   // The left edge of each field.
    float starts[MOST];  // The x where each field's value starts.
    // One item to ImGui, so that a tooltip shows over every field.
    ImGui::BeginGroup();
    for (int i = 0; i < count; ++i) {
        if (i > 0) ImGui::SameLine(0.0f, gap);
        ImGui::PushID(i);
        ImGui::SetNextItemWidth(width);
        const NumberDrawn drawn = numberField(&values[i], unlabeled(row.spec), (row.mixed >> i) & 1u);
        if (drawn.changed) edited.bits |= 1u << i;
        starts[i] = drawn.textStart;
        ImGui::PopID();
        lefts[i] = ImGui::GetItemRectMin().x;
    }
    ImGui::EndGroup();
    if (row.marks == Marks::None) return edited;

    // All the letters or none: a row with only some looks broken.
    const char* const* letters = row.marks == Marks::Axes ? AXES : CHANNELS;
    const float pad = ImGui::GetStyle().FramePadding.x;
    EditorStyle::pushCaptionFont();
    const float room = pad + ImGui::CalcTextSize("X").x + gap;
    bool clear = true;
    for (int i = 0; i < count; ++i) clear = clear && starts[i] >= lefts[i] + room;
    if (clear) {
        ImDrawList* dl    = ImGui::GetWindowDrawList();
        const float top   = ImGui::GetItemRectMin().y;
        const float y     = top + (ImGui::GetItemRectSize().y - ImGui::GetFontSize()) * 0.5f;
        const ImU32 label = ImGui::GetColorU32(EditorStyle::TEXT_LABEL);
        for (int i = 0; i < count; ++i) {
            const ImU32 ink = row.marks == Marks::Axes ? EditorStyle::axisU32(i) : label;
            dl->AddText(ImVec2(lefts[i] + pad, y), ink, letters[i]);
        }
    }
    ImGui::PopFont();
    return edited;
}

constexpr float COLOR_PICKER_WIDTH = 280.0f;  ///< In design pixels.

// The parts of a color's edit (EditedParts). A pick, a hex code or a drop gives red, green and blue together, because one alone would be another color.
constexpr uint32_t RGB_PARTS  = 0b0111;
constexpr uint32_t ALPHA_PART = 0b1000;

// A channel as the screen shows it. The sRGB curve goes on past 1, so that a light keeps its strength while its hue is edited.
float shownOf(float stored, ColorOf of) {
    if (of == ColorOf::Screen) return stored;
    const double light = stored;
    const double shown = light <= 0.0031308 ? light * 12.92 : 1.055 * std::pow(light, 1.0 / 2.4) - 0.055;
    return static_cast<float>(shown);
}

float storedOf(float shown, ColorOf of) {
    if (of == ColorOf::Screen) return shown;
    const double seen  = shown;
    const double light = seen <= 0.04045 ? seen / 12.92 : std::pow((seen + 0.055) / 1.055, 2.4);
    return static_cast<float>(light);
}

bool hasHex(const float* rgb) {
    return std::min({rgb[0], rgb[1], rgb[2]}) >= 0.0f && std::max({rgb[0], rgb[1], rgb[2]}) <= 1.0f;
}

void writeHex(char (&text)[16], const float* rgb, ColorOf of) {
    const auto byteOf = [&](int i) {
        return static_cast<int>(std::clamp(shownOf(rgb[i], of), 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    std::snprintf(text, sizeof(text), "#%02X%02X%02X", byteOf(0), byteOf(1), byteOf(2));
}

EditedParts colorPicker(float* rgba, int channels, ColorOf of, MixedParts mixed) {
    const bool alpha = channels == 4;
    const float width = EditorStyle::px(COLOR_PICKER_WIDTH);
    ImGuiColorEditFlags flags = ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoSidePreview
        | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoOptions | ImGuiColorEditFlags_Float
        | ImGuiColorEditFlags_PickerHueBar | ImGuiColorEditFlags_InputRGB;
    flags |= alpha
        ? ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf
        : ImGuiColorEditFlags_NoAlpha;
    const float shown[3] = {shownOf(rgba[0], of), shownOf(rgba[1], of), shownOf(rgba[2], of)};
    float picked[4] = {shown[0], shown[1], shown[2], alpha ? rgba[3] : 1.0f};
    ImGui::SetNextItemWidth(width);
    ImGui::ColorPicker4("##square", picked, flags);
    EditedParts edited = false;
    // A channel that was not picked keeps its number, which the curve and back would round.
    for (int i = 0; i < 3; ++i) {
        if (picked[i] == shown[i]) continue;
        rgba[i] = storedOf(picked[i], of);
        edited.bits |= RGB_PARTS;
    }
    if (alpha && picked[3] != rgba[3]) {
        rgba[3] = picked[3];
        edited.bits |= ALPHA_PART;
    }

    // Fields for the exact numbers, which go over 1 for a light brighter than white.
    const float speed = dragSpeed(std::max({rgba[0], rgba[1], rgba[2]}), 0.001f);
    const FieldsRow numbers{{"##v", 0.0f, FLT_MAX, speed, "%.3f"}, mixed, Marks::Channels};
    edited.bits |= fieldsRow(rgba, channels, width, numbers).bits;
    if (alpha) rgba[3] = std::min(rgba[3], 1.0f);

    // A color brighter than 1 has no hex code.
    char hex[16] = "";
    if (hasHex(rgba)) writeHex(hex, rgba, of);
    ImGui::SetNextItemWidth(width);
    if (ImGui::InputTextWithHint(
        "##hex",
        "Past 1: no hex",
        hex,
        sizeof(hex),
        ImGuiInputTextFlags_CharsUppercase
    )) {
        const char* digits = hex[0] == '#' ? hex + 1 : hex;
        unsigned int red   = 0;
        unsigned int green = 0;
        unsigned int blue  = 0;
        if (std::strlen(digits) == 6 && std::sscanf(digits, "%02X%02X%02X", &red, &green, &blue) == 3) {
            rgba[0] = storedOf(static_cast<float>(red) / 255.0f, of);
            rgba[1] = storedOf(static_cast<float>(green) / 255.0f, of);
            rgba[2] = storedOf(static_cast<float>(blue) / 255.0f, of);
            edited.bits |= RGB_PARTS;
        }
    }
    return edited;
}

constexpr const char* COLOR_DRAG = "VKM_COLOR";  ///< The ImGui payload type of a ColorDrag.

// A color dragged from one swatch to another. ImGui's own would carry the swatch's scaled color, and not say what its numbers stand for.
struct ColorDrag {
    float   rgba[4];
    int     channels;
    ColorOf of;
};

void offerColor(const ColorDrag& color, const ImVec4& swatch, ImGuiColorEditFlags look) {
    if (!ImGui::BeginDragDropSource()) return;
    const float height = ImGui::GetFrameHeight();
    ImGui::SetDragDropPayload(COLOR_DRAG, &color, sizeof(color), ImGuiCond_Once);
    ImGui::ColorButton("##carried", swatch, look, ImVec2(height, height));
    ImGui::EndDragDropSource();
}

EditedParts acceptColor(float* rgba, int channels, ColorOf of) {
    EditedParts dropped = false;
    if (!ImGui::BeginDragDropTarget()) return dropped;
    const ImGuiPayload* drop = ImGui::AcceptDragDropPayload(COLOR_DRAG);
    if (drop) {
        ColorDrag given;
        std::memcpy(&given, drop->Data, sizeof(given));
        // One of the other kind is taken as its swatch shows it, so that a light brighter than 1 keeps its hue.
        const ImVec4 swatch  = swatchColor(given.rgba, 1.0f, given.of);
        const float  seen[3] = {swatch.x, swatch.y, swatch.z};
        for (int i = 0; i < 3; ++i) rgba[i] = given.of == of ? given.rgba[i] : storedOf(seen[i], of);
        dropped.bits = RGB_PARTS;
        if (channels == 4 && given.channels == 4) {
            rgba[3] = given.rgba[3];
            dropped.bits |= ALPHA_PART;
        }
    }
    ImGui::EndDragDropTarget();
    return dropped;
}

void drawHex(const float* rgba, ColorOf of, const ImRect& swatch, float hexWidth) {
    char text[16];
    writeHex(text, rgba, of);
    const float height = ImGui::GetFrameHeight();
    EditorStyle::pushCaptionFont();
    const ImVec2 words = ImGui::CalcTextSize(text);
    const ImVec2 at(swatch.Max.x + hexWidth - words.x, swatch.Min.y + (height - words.y) * 0.5f);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::TEXT_LABEL);
    ImGui::RenderText(at, text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

// Past the window's edge the picker would become a separate window of the desktop.
void openPicker(const ImRect& swatch) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiViewport* view = ImGui::GetWindowViewport();
    const float wide = EditorStyle::px(COLOR_PICKER_WIDTH) + style.WindowPadding.x * 2.0f;
    const float left = std::min(swatch.Min.x, view->WorkPos.x + view->WorkSize.x - wide);
    const bool below = swatch.Max.y < view->WorkPos.y + view->WorkSize.y * 0.5f;
    const ImVec2 at(left, below ? swatch.Max.y + style.ItemSpacing.y : swatch.Min.y - style.ItemSpacing.y);
    ImGui::OpenPopup("##picker");
    ImGui::SetNextWindowPos(at, ImGuiCond_Always, ImVec2(0.0f, below ? 0.0f : 1.0f));
}

} // namespace

EditedParts floatFields(float* values, int count, const FieldSpec<float>& spec, MixedParts mixed) {
    const float row = ImGui::GetContentRegionAvail().x;
    return fieldsRow(values, count, row, {spec, mixed, Marks::None});
}

EditedParts vec3Fields(float* values, const FieldSpec<float>& spec, MixedParts mixed) {
    const float row = ImGui::GetContentRegionAvail().x;
    return fieldsRow(values, 3, row, {spec, mixed, Marks::Axes});
}

ImVec4 swatchColor(const float* rgb, float alpha, ColorOf of) {
    const float brightest = std::max({rgb[0], rgb[1], rgb[2], 1.0f});
    const auto  at        = [&](int i) { return shownOf(rgb[i] / brightest, of); };
    return ImVec4(at(0), at(1), at(2), alpha);
}

EditedParts colorField(const char* id, float* rgba, int channels, ColorOf of, MixedParts mixedParts) {
    VKM_ASSERT(channels == 3 || channels == 4, "a color of %d channels, not 3 or 4", channels);
    const bool alpha = channels == 4;
    const bool mixed = mixedParts != 0;
    ImGui::PushID(id);

    // Every hex code gets the same room, so that the swatch's edge stays still while the color changes.
    const ImGuiStyle& style = ImGui::GetStyle();
    const bool hex = !mixed && hasHex(rgba);
    EditorStyle::pushCaptionFont();
    const float hexWidth = hex ? ImGui::CalcTextSize("#DDDDDD").x + style.ItemInnerSpacing.x : 0.0f;
    ImGui::PopFont();
    const float height = ImGui::GetFrameHeight();
    const ImVec2 size(std::max(ImGui::CalcItemWidth() - hexWidth, height), height);

    const ImVec4 swatch = swatchColor(rgba, alpha ? rgba[3] : 1.0f, of);
    const ImGuiColorEditFlags look = ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop
        | (alpha ? ImGuiColorEditFlags_AlphaPreviewHalf : ImGuiColorEditFlags_NoAlpha);
    // One item to ImGui, so that a tooltip shows over the hex code too.
    ImGui::BeginGroup();
    const bool clicked = mixed
        ? mixedField("##swatch", size)
        : ImGui::ColorButton("##swatch", swatch, look, size);
    const ImRect shown(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    if (!mixed) {
        offerColor({{rgba[0], rgba[1], rgba[2], alpha ? rgba[3] : 1.0f}, channels, of}, swatch, look);
    }
    EditedParts edited = acceptColor(rgba, channels, of);
    if (hex) {
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::Dummy(ImVec2(hexWidth, height));
        if (hasHex(rgba)) drawHex(rgba, of, shown, hexWidth);
    }
    ImGui::EndGroup();
    if (clicked) openPicker(shown);
    if (ImGui::BeginPopup("##picker")) {
        edited.bits |= colorPicker(rgba, channels, of, mixedParts).bits;
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return edited;
}

void drawPropertyLabel(const char* label, const char* tip, const ImVec4& ink) {
    ImGui::AlignTextToFramePadding();

    // Measured from where the row starts, so that an indented label does not run under its widget.
    const float startX = ImGui::GetCursorPosX();
    const float colW   = EditorStyle::labelWidth();
    const float maxW   = colW - ImGui::GetStyle().ItemSpacing.x;
    const bool  fits   = ImGui::CalcTextSize(label).x <= maxW;

    ImGui::PushStyleColor(ImGuiCol_Text, ink);
    if (fits) {
        ImGui::TextUnformatted(label);
    } else {
        // Half a UTF-8 sequence would show as a box.
        const std::string_view text(label);
        const float budget = maxW - ImGui::CalcTextSize("..").x;
        size_t kept = 0;
        for (size_t end = 0; end < text.size();) {
            Utf8::next(text, end);
            if (ImGui::CalcTextSize(label, label + end).x > budget) break;
            kept = end;
        }
        const std::string clipped = std::string(text.substr(0, kept)) + "..";
        ImGui::TextUnformatted(clipped.c_str());
    }
    ImGui::PopStyleColor();
    if ((!fits || tip) && ImGui::BeginItemTooltip()) {
        if (!fits) ImGui::TextUnformatted(label);
        if (tip) ImGui::TextUnformatted(tip);
        ImGui::EndTooltip();
    }

    ImGui::SameLine(startX + colW);
    ImGui::SetNextItemWidth(-1);
}

bool searchField(const char* id, char* buf, size_t size, float width, const char* hint) {
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)
        && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F, ImGuiInputFlags_RouteFocused)) {
        ImGui::SetKeyboardFocusHere();
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float side  = ImGui::GetFontSize();
    const float inset = style.FramePadding.x + side + EditorStyle::px(EditorStyle::TIGHT);
    ImGui::SetNextItemWidth(width);
    ImGui::SetNextItemAllowOverlap();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(inset, style.FramePadding.y));
    bool changed = ImGui::InputTextWithHint(id, hint, buf, size, ImGuiInputTextFlags_EscapeClearsAll);
    ImGui::PopStyleVar();

    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiLastItemData field = g.LastItemData;
    const ImRect& rect = field.Rect;
    const float midY = (rect.Min.y + rect.Max.y) * 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 faint = ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY);
    const ImVec2 glyph(rect.Min.x + style.FramePadding.x + side * 0.5f, midY);
    drawEditorIcon(dl, EditorIcon::Search, glyph, side * 0.36f, faint);
    if (buf[0] == '\0') return changed;

    // The field allows the overlap, so the cross gets the click and the field stays ImGui's last item.
    const float box = rect.GetHeight();
    ImGui::SetCursorScreenPos(ImVec2(rect.Max.x - box, rect.Min.y));
    ImGui::PushID(id);
    const bool cleared = ImGui::InvisibleButton("##clear", ImVec2(box, box));
    const bool hot     = ImGui::IsItemHovered();
    ImGui::PopID();
    const ImU32 ink = hot ? ImGui::GetColorU32(EditorStyle::TEXT_LABEL) : faint;
    drawEditorIcon(dl, EditorIcon::Cross, ImVec2(rect.Max.x - box * 0.5f, midY), side * 0.30f, ink);
    g.LastItemData = field;
    if (cleared) {
        buf[0]  = '\0';
        changed = true;
    }
    return changed;
}

const char* listSearch(bool shown) {
    static char s_needle[64] = {};
    const bool opening = ImGui::IsWindowAppearing();
    if (opening) s_needle[0] = '\0';
    if (!shown) return "";
    if (opening) ImGui::SetKeyboardFocusHere();
    // An empty field of ImGui's only lets go of the keyboard at an Escape.
    const bool leaves = s_needle[0] == '\0' && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    searchField("##search", s_needle, sizeof(s_needle), -1.0f);
    if (leaves) ImGui::CloseCurrentPopup();
    ImGui::Separator();
    return s_needle;
}

void factRow(const char* label, const char* value) {
    drawPropertyLabel(label);
    const std::string shown = elidedLine(value, ImGui::GetContentRegionAvail().x);
    ImGui::TextUnformatted(shown.c_str());
    if (shown != value) ImGui::SetItemTooltip("%s", value);
}

} // namespace Vkm::Engine

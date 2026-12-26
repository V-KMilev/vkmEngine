#include "ui/value_widgets.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "ecs/scene.h"
#include "entity_labels.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/lists.h"

namespace Vkm::Engine {

namespace {

float shownStep(const char* format) {
    const char* dot  = format ? std::strchr(format, '.') : nullptr;
    const int places = dot ? std::atoi(dot + 1) : 3;
    return std::pow(10.0f, -static_cast<float>(places));
}

constexpr float WHOLE_STEP = 0.1f;  ///< A whole number takes ten pixels of drag.

constexpr const char* DIFFERS = "Differs across the selection";  ///< In the tooltip of a row's label and of its widget.

float dragSpeedOf(const FieldInfo& info, float magnitude, const char* format) {
    float speed = dragSpeed(magnitude, shownStep(format));
    if (info.max > info.min) speed = std::min(speed, (info.max - info.min) / 100.0f);
    return speed;
}

float lowOf(const FieldInfo& info)  { return info.max > info.min ? info.min : 0.0f; }
float highOf(const FieldInfo& info) { return info.max > info.min ? info.max : 0.0f; }

FieldInfo inDegrees(const FieldInfo& info) {
    FieldInfo degrees = info;
    degrees.min = glm::degrees(info.min);
    degrees.max = glm::degrees(info.max);
    return degrees;
}

bool editScalar(const FieldInfo& info, float& value, const char* format, MixedParts mixed, bool slider) {
    ImGui::SetNextItemWidth(-1.0f);
    FieldSpec<float> spec{"##v", lowOf(info), highOf(info), 0.0f, format};
    if (slider && info.max > info.min) return sliderFloat(&value, spec, mixed);
    spec.step = dragSpeedOf(info, value, format);
    return dragFloat(&value, spec, mixed);
}

} // namespace

bool editFloat(const FieldInfo& info, float& value, const RowLook& look) {
    const bool slider = look.shown == Shown::Slider;
    if (look.shown != Shown::Angle) {
        return editScalar(info, value, look.format ? look.format : "%.2f", look.mixed, slider);
    }
    float degrees = glm::degrees(value);
    const char* format = look.format ? look.format : "%.1f deg";
    if (!editScalar(inDegrees(info), degrees, format, look.mixed, false)) return false;
    value = glm::radians(degrees);
    return true;
}

bool editInt(const FieldInfo& info, int& value, const RowLook& look) {
    const int lo = static_cast<int>(lowOf(info));
    const int hi = static_cast<int>(highOf(info));
    ImGui::SetNextItemWidth(-1.0f);
    if (look.shown == Shown::Slider && hi > lo) return sliderInt(&value, {"##v", lo, hi}, look.mixed);
    const float speed = dragSpeed(static_cast<float>(value), WHOLE_STEP);
    return dragInt(&value, {"##v", lo, hi, speed}, look.mixed);
}

bool editU32(const FieldInfo& info, uint32_t& value, MixedParts mixed) {
    // ImGui's own unsigned drag wraps below zero.
    const int hi = info.max > info.min ? static_cast<int>(info.max) : std::numeric_limits<int>::max();
    const int lo = static_cast<int>(std::max(info.min, 0.0f));
    int staged = static_cast<int>(std::min<uint32_t>(value, static_cast<uint32_t>(hi)));
    const float speed = dragSpeed(static_cast<float>(staged), WHOLE_STEP);
    ImGui::SetNextItemWidth(-1.0f);
    if (!dragInt(&staged, {"##v", lo, hi, speed}, mixed)) return false;
    value = static_cast<uint32_t>(std::max(staged, lo));
    return true;
}

EditedParts editVec2(const FieldInfo& info, glm::vec2& value, const RowLook& look) {
    const char* format = look.format ? look.format : "%.2f";
    const float speed  = dragSpeedOf(info, std::max(std::abs(value.x), std::abs(value.y)), format);
    const FieldSpec<float> spec{"##v", lowOf(info), highOf(info), speed, format};
    return floatFields(glm::value_ptr(value), 2, spec, look.mixed);
}

EditedParts editVec3(const FieldInfo& info, glm::vec3& value, const RowLook& look) {
    if (look.shown == Shown::Color || namesAColor(info.name)) {
        ImGui::SetNextItemWidth(-1.0f);
        return colorField("##v", glm::value_ptr(value), 3, ColorOf::Light, look.mixed);
    }
    const char* format = look.format ? look.format : "%.2f";
    const float most   = std::max({std::abs(value.x), std::abs(value.y), std::abs(value.z)});
    const float speed  = dragSpeedOf(info, most, format);
    return vec3Fields(glm::value_ptr(value), {"##v", lowOf(info), highOf(info), speed, format}, look.mixed);
}

EditedParts editVec4(const FieldInfo& info, glm::vec4& value, const RowLook& look) {
    if (look.shown == Shown::Color || namesAColor(info.name)) {
        ImGui::SetNextItemWidth(-1.0f);
        return colorField("##v", glm::value_ptr(value), 4, ColorOf::Screen, look.mixed);
    }
    const char* format = look.format ? look.format : "%.2f";
    const float first  = std::max(std::abs(value.x), std::abs(value.y));
    const float most   = std::max(first, std::max(std::abs(value.z), std::abs(value.w)));
    const float speed  = dragSpeedOf(info, most, format);
    const FieldSpec<float> spec{"##v", lowOf(info), highOf(info), speed, format};
    return floatFields(glm::value_ptr(value), 4, spec, look.mixed);
}

bool editRange(const FieldInfo& info, Math::FloatRange& value, const RowLook& look) {
    const bool angle = look.shown == Shown::Angle;
    const FieldInfo bounds = angle ? inDegrees(info) : info;
    const Math::FloatRange degrees{glm::degrees(value.min), glm::degrees(value.max)};
    Math::FloatRange staged = angle ? degrees : value;
    const char* fmt = look.format ? look.format : angle ? "%.0f deg" : "%.2f";
    const float size  = std::max(std::abs(staged.min), std::abs(staged.max));
    const float speed = dragSpeedOf(bounds, size, fmt);

    const bool  bounded = bounds.max > bounds.min;
    const float gap     = EditorStyle::px(EditorStyle::TIGHT);
    const float width   = (ImGui::GetContentRegionAvail().x - gap) * 0.5f;
    const float least   = bounded ? lowOf(bounds) : -FLT_MAX;
    const float most    = bounded ? highOf(bounds) : FLT_MAX;
    // ImGui takes equal limits to mean no limits, so an end with no room to move is read only.
    const auto end = [&](const char* id, float& at, float from, float to) {
        const ImGuiSliderFlags flags = PROP_CLAMP | (from == to ? ImGuiSliderFlags_ReadOnly : 0);
        ImGui::SetNextItemWidth(width);
        return dragFloat(&at, {id, from, to, speed, fmt, nullptr, flags}, look.mixed != 0);
    };
    // One item to ImGui, so that a tooltip shows over both ends.
    ImGui::BeginGroup();
    bool changed = end("##min", staged.min, least, std::min(most, staged.max));
    ImGui::SameLine(0.0f, gap);
    changed |= end("##max", staged.max, std::max(least, staged.min), most);
    ImGui::EndGroup();
    if (!changed) return false;
    value = angle ? Math::FloatRange{glm::radians(staged.min), glm::radians(staged.max)} : staged;
    return true;
}

RowAsk rowLabel(const char* label, const char* tip, bool overridden, bool mixed) {
    drawPropertyLabel(label, tip, overridden ? EditorStyle::ACCENT : EditorStyle::TEXT_LABEL);
    if ((overridden || mixed) && ImGui::BeginItemTooltip()) {
        if (overridden) ImGui::TextUnformatted("Overridden by this instance");
        if (mixed) ImGui::TextUnformatted(DIFFERS);
        ImGui::EndTooltip();
    }
    RowAsk asked = RowAsk::None;
    ImGui::PushID(label);
    if (ImGui::BeginPopupContextItem("##rowMenu")) {
        if (ImGui::MenuItem("Reset to Default")) asked = RowAsk::Reset;
        if (overridden && ImGui::MenuItem("Revert to Prefab")) asked = RowAsk::Revert;
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return asked;
}

void rowTooltip(const char* tip, bool mixed) {
    if (!tip && !mixed) return;
    if (!ImGui::IsItemHovered()) return;
    // ImGui times the hover delay of one item only, the last that asked. Asking here would restart it each frame, and the tooltip of a part, such as a curve's key row, would never show.
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const bool partOn     = g.HoveredId != 0 && g.HoveredId != ImGui::GetItemID();
    if (partOn && g.HoverItemDelayId == g.HoveredId) return;
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
    if (!ImGui::BeginTooltipEx(ImGuiTooltipFlags_OverridePrevious, ImGuiWindowFlags_None)) return;
    if (tip) ImGui::TextUnformatted(tip);
    if (mixed) ImGui::TextUnformatted(DIFFERS);
    ImGui::EndTooltip();
}

bool drawVec3Control(const char* label, const char* tip, float* values, float speed) {
    const RowAsk asked = rowLabel(label, tip, false, false);
    ImGui::PushID(label);
    bool changed = static_cast<bool>(vec3Fields(values, {"##v", 0.0f, 0.0f, speed, "%.2f"}));
    rowTooltip(tip, false);
    ImGui::PopID();
    if (asked == RowAsk::Reset) {
        for (int i = 0; i < 3; ++i) values[i] = 0.0f;
        changed = true;
    }
    return changed;
}

namespace {

// The copies of a prefab hold the same names, so a part names the root of its instance too.
std::string placedName(const Scene& scene, EntityId entity) {
    std::string name     = entityName(scene, entity).buf;
    const EntityId above = HierarchyOperations::parentOf(scene, entity);
    if (!above) return name;
    name += std::string(" (in ") + entityName(scene, above).buf;
    const EntityId instance = Prefab::instanceRootOf(scene, above);
    if (instance && instance != above) name += std::string(", ") + entityName(scene, instance).buf;
    return name + ")";
}

} // namespace

bool pickEntity(const Scene& scene, EntityId self, EntityId& target) {
    EntityName preview{"None"};
    if (scene.isAlive(target)) preview = entityName(scene, target);
    const bool prefabOwned = static_cast<bool>(Prefab::instanceRootOf(scene, self));
    // A group, so that the row's own tooltip leaves the combo its one (rowTooltip).
    ImGui::BeginGroup();
    ImGui::BeginDisabled(prefabOwned);
    std::vector<EntityId> listed;
    const bool changed = [&] {
        const int picked = searchCombo("##v", preview, [&] {
            std::vector<ComboRow> rows;
            rows.push_back({"None", !scene.isAlive(target)});
            scene.forEachEntity([&](EntityId other) {
                if (other == self) return;
                listed.push_back(other);
                rows.push_back({placedName(scene, other), other == target});
            });
            return rows;
        });
        if (picked < 0) return false;
        const EntityId was = target;
        target = picked == 0 ? EntityId{} : listed[static_cast<size_t>(picked) - 1];
        return target != was;
    }();
    ImGui::EndDisabled();
    if (prefabOwned) ImGui::SetItemTooltip("Set in the prefab: an override cannot name an entity");
    ImGui::EndGroup();
    return changed;
}

namespace {

constexpr int PREVIEW_SAMPLES = 48;

constexpr float PLOT_HEADROOM  = 1.15f;  ///< How many times the curve's peak the plot's height is.
constexpr float PLOT_HEIGHT    = 40.0f;  ///< In design pixels.
constexpr float KEY_TIME_WIDTH = 56.0f;  ///< The width of a key row's time field, in design pixels.

template <typename Key>
void sortByTime(std::vector<Key>& keys) {
    const auto earlier = [](const Key& a, const Key& b) { return a.time < b.time; };
    std::stable_sort(keys.begin(), keys.end(), earlier);
}

template <typename Key>
float newKeyTime(const std::vector<Key>& keys) {
    std::vector<float> times{0.0f, 1.0f};
    for (const Key& key : keys) times.push_back(std::clamp(key.time, 0.0f, 1.0f));
    std::sort(times.begin(), times.end());
    float at     = 0.5f;
    float widest = -1.0f;
    for (size_t i = 1; i < times.size(); ++i) {
        if (times[i] - times[i - 1] <= widest) continue;
        widest = times[i] - times[i - 1];
        at     = 0.5f * (times[i] + times[i - 1]);
    }
    return at;
}

template <typename Key, typename Edit, typename Make>
bool keyRows(std::vector<Key>& keys, Edit&& edit, Make&& makeKey) {
    bool changed  = false;
    bool timed    = false;
    bool dragging = false;
    const float timeWidth = EditorStyle::px(KEY_TIME_WIDTH);
    const bool removed = drawEntries(keys, [&](size_t i) {
        ImGui::SetNextItemWidth(timeWidth);
        timed    |= dragFloat(&keys[i].time, {"##time", 0.0f, 1.0f, 0.005f, "%.2f"});
        dragging |= ImGui::IsItemActive();
        timed    |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SetItemTooltip("Where in the life, 0 at birth to 1 at death");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-removeRoom());
        changed |= edit(keys[i]);
        return removeButton("remove", "Remove this key");
    });
    if (ImGui::Button("Add Key")) {
        keys.push_back(makeKey(newKeyTime(keys)));
        timed = true;
    }
    // A row's id is its index, so sorting during a drag would move the drag to another key. `timed` is also set in the frame that releases the mouse.
    if (timed && !dragging) sortByTime(keys);
    return changed || timed || removed;
}

void previewTooltip(const char* tooltip) {
    if (tooltip) ImGui::SetItemTooltip("%s", tooltip);
}

bool curveWidget(Math::Curve& curve, float lo, float hi, const char* tooltip, bool mixed) {
    ImGui::BeginGroup();
    const float plotHeight = EditorStyle::px(PLOT_HEIGHT);
    if (mixed) {
        mixedField("##plot", ImVec2(ImGui::GetContentRegionAvail().x, plotHeight));
    } else {
        // Scaled to the highest allowed value, a low curve would look flat.
        std::array<float, PREVIEW_SAMPLES> values{};
        float top = lo;
        for (int i = 0; i < PREVIEW_SAMPLES; ++i) {
            values[i] = curve.at(static_cast<float>(i) / static_cast<float>(PREVIEW_SAMPLES - 1));
            top       = std::max(top, values[i]);
        }
        top = top > lo ? lo + (top - lo) * PLOT_HEADROOM : lo + 1.0f;
        const ImVec2 plot(-1.0f, plotHeight);
        ImGui::PlotLines("##plot", values.data(), PREVIEW_SAMPLES, 0, nullptr, lo, top, plot);
    }
    previewTooltip(tooltip);

    const auto value = [&](Math::CurveKey& key) {
        return dragFloat(&key.value, {"##value", lo, hi, 0.01f, "%.2f"});
    };
    const auto makeKey = [&](float t) { return Math::CurveKey{t, curve.at(t)}; };
    const bool changed = keyRows(curve.keys, value, makeKey);
    ImGui::EndGroup();
    return changed;
}

bool gradientWidget(Math::Gradient& gradient, const char* tooltip, bool mixed) {
    ImGui::BeginGroup();
    const float width  = ImGui::GetContentRegionAvail().x;
    const float height = ImGui::GetFrameHeight();
    if (mixed) {
        mixedField("##strip", ImVec2(width, height));
    } else {
        const ImVec2 at   = ImGui::GetCursorScreenPos();
        ImDrawList*  draw = ImGui::GetWindowDrawList();
        const ImVec2 end(at.x + width, at.y + height);
        ImGui::RenderColorRectWithAlphaCheckerboard(
            draw,
            at,
            end,
            EditorStyle::CLEAR_U32,
            height * 0.5f,
            ImVec2(0.0f, 0.0f)
        );
        const auto colorAt = [&](float t) {
            const glm::vec4 c = gradient.at(t);
            return ImGui::ColorConvertFloat4ToU32(swatchColor(glm::value_ptr(c), c.w, ColorOf::Light));
        };
        for (int i = 0; i + 1 < PREVIEW_SAMPLES; ++i) {
            const float t0 = static_cast<float>(i) / static_cast<float>(PREVIEW_SAMPLES - 1);
            const float t1 = static_cast<float>(i + 1) / static_cast<float>(PREVIEW_SAMPLES - 1);
            const ImU32 c0 = colorAt(t0);
            const ImU32 c1 = colorAt(t1);
            draw->AddRectFilledMultiColor(
                ImVec2(at.x + width * t0, at.y),
                ImVec2(at.x + width * t1, at.y + height),
                c0,
                c1,
                c1,
                c0
            );
        }
        ImGui::Dummy(ImVec2(width, height));
    }
    previewTooltip(tooltip);

    const auto color = [&](Math::GradientKey& key) {
        return static_cast<bool>(colorField("##color", glm::value_ptr(key.color), 4, ColorOf::Light));
    };
    const auto makeKey = [&](float t) { return Math::GradientKey{t, gradient.at(t)}; };
    const bool changed = keyRows(gradient.keys, color, makeKey);
    ImGui::EndGroup();
    return changed;
}

} // namespace

bool editCurve(const FieldInfo& info, Math::Curve& value, MixedParts mixed) {
    return curveWidget(value, lowOf(info), info.max > info.min ? info.max : 1.0f, info.tip, mixed != 0);
}

bool editGradient(const FieldInfo& info, Math::Gradient& value, MixedParts mixed) {
    return gradientWidget(value, info.tip, mixed != 0);
}

bool editText(std::string& value, MixedParts mixed) {
    ImGui::SetNextItemWidth(-1.0f);
    if (mixed == 0) return ImGui::InputText("##v", &value);
    // Only Enter counts, so leaving the field or Escape does not empty the selected entities' texts.
    std::string typed;
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImGui::GetStyleColorVec4(ImGuiCol_Text));
    const bool entered = ImGui::InputTextWithHint(
        "##v",
        MIXED_DASH,
        &typed,
        ImGuiInputTextFlags_EnterReturnsTrue
    );
    ImGui::PopStyleColor();
    if (entered) value = typed;
    return entered;
}

} // namespace Vkm::Engine

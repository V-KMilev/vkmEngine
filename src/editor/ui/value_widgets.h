#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>

#include <imgui.h>
#include <glm/glm.hpp>

#include "base/math/curve.h"
#include "base/math/float_range.h"
#include "base/reflect/enum_names.h"
#include "base/reflect/field_info.h"
#include "base/reflect/reflect.h"
#include "ecs/entity.h"
#include "resource/asset_ref.h"
#include "ui/asset/asset_combo.h"
#include "ui/field_label.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

class PreviewCache;
class ResourceManager;
class Scene;
class Toasts;

/// How a row shows its value where the type leaves a choice.
enum class Shown : uint8_t { Plain, Slider, Angle, Color };

/// How a row's widget shows its value.
struct RowLook {
    const char* format = nullptr;       ///< The printf format of a number, or null for the type's default.
    Shown       shown  = Shown::Plain;
    MixedParts  mixed  = 0;             ///< The parts of the value that differ.
};

/// Where the row of an asset handle or an entity reference gets its list.
struct RowSources {
    ResourceManager& resources;
    PreviewCache&    previews;
    Toasts&          toasts;
    const Scene*     world = nullptr;  ///< Null when no row is an entity reference.
    EntityId         self;             ///< The entity whose rows are drawn. The list leaves it out.
};

bool editFloat(const FieldInfo& info, float& value, const RowLook& look);
bool editInt(const FieldInfo& info, int& value, const RowLook& look);
bool editU32(const FieldInfo& info, uint32_t& value, MixedParts mixed);
bool editVec2(const FieldInfo& info, glm::vec2& value, const RowLook& look);
bool editVec3(const FieldInfo& info, glm::vec3& value, const RowLook& look);
bool editVec4(const FieldInfo& info, glm::vec4& value, const RowLook& look);
bool editRange(const FieldInfo& info, Math::FloatRange& value, const RowLook& look);
bool editCurve(const FieldInfo& info, Math::Curve& value, MixedParts mixed);
bool editGradient(const FieldInfo& info, Math::Gradient& value, MixedParts mixed);

/// Draw a text field. With @p mixed, only Enter gives every selected entity the typed text.
bool editText(std::string& value, MixedParts mixed);

/**
 * @brief Draw a combo that picks another entity of the scene. It is disabled inside a prefab instance, because an override cannot name an entity.
 *
 * @param scene  The scene that holds both entities.
 * @param self   The entity whose card is drawn. The list leaves it out.
 * @param target Written on a pick.
 * @return Whether a pick changed @p target.
 */
bool pickEntity(const Scene& scene, EntityId self, EntityId& target);

/**
 * @brief Draw the widget that edits a value of type @p M.
 *
 * A vec3 or a vec4 is edited as a color when the field's name ends in "color", or with Shown::Color. An angle is stored in radians and shown in degrees.
 *
 * @param info   The field's name, range and tooltip. The range also limits a typed value.
 * @param value  Edited in place.
 * @param look   How to show the value.
 * @param assets Lists assets and entities. Null when @p M is neither an asset handle nor an entity.
 * @return Whether it was edited this frame.
 */
template <typename M>
bool editWidget(const FieldInfo& info, M& value, const RowLook& look, const RowSources* assets) {
    if constexpr (std::is_same_v<M, bool>) {
        return checkbox("##v", &value, look.mixed);
    } else if constexpr (std::is_same_v<M, float>) {
        return editFloat(info, value, look);
    } else if constexpr (std::is_same_v<M, int>) {
        return editInt(info, value, look);
    } else if constexpr (std::is_same_v<M, uint32_t>) {
        return editU32(info, value, look.mixed);
    } else if constexpr (std::is_same_v<M, uint16_t>) {
        uint32_t staged = value;
        if (!editU32(info, staged, look.mixed)) return false;
        value = static_cast<uint16_t>(staged);
        return true;
    } else if constexpr (std::is_same_v<M, glm::vec2>) {
        return editVec2(info, value, look);
    } else if constexpr (std::is_same_v<M, glm::vec3>) {
        return editVec3(info, value, look);
    } else if constexpr (std::is_same_v<M, glm::vec4>) {
        return editVec4(info, value, look);
    } else if constexpr (std::is_same_v<M, std::string>) {
        return editText(value, look.mixed);
    } else if constexpr (std::is_same_v<M, Math::FloatRange>) {
        return editRange(info, value, look);
    } else if constexpr (std::is_same_v<M, Math::Curve>) {
        return editCurve(info, value, look.mixed);
    } else if constexpr (std::is_same_v<M, Math::Gradient>) {
        return editGradient(info, value, look.mixed);
    } else if constexpr (std::is_enum_v<M> && Reflect::HAS_ENUM_NAMES<M>) {
        return drawEnumCombo("##v", value, look.mixed);
    } else if constexpr (IsAssetRef<M>::value) {
        using Asset = typename M::Asset;
        Handle<Asset> picked = value;
        const AssetSlot slot{"##v", nullptr, look.mixed};
        if (!pickAsset<Asset>(
            slot,
            assets->resources,
            assets->previews,
            assets->toasts,
            picked
        )) return false;
        value = picked;  // Assigning a handle drops the name that an AssetRef keeps of an asset that was not found.
        return true;
    } else if constexpr (std::is_same_v<M, EntityId>) {
        return pickEntity(*assets->world, assets->self, value);
    } else {
        static_assert(Reflect::DEPENDENT_FALSE<M>, "no widget edits this type: the card's own does");
        return false;
    }
}

/**
 * @brief Draw a whole row outside a card: the label, the widget that editWidget picks, and the tooltip over both.
 *
 * @param info   The field's name, range and tooltip.
 * @param value  Edited in place. Not an asset handle or an entity, which need a list to pick from.
 * @param format The printf format of a number, or null for the type's default.
 * @return Whether it was edited this frame.
 */
template <typename M>
bool editValue(const FieldInfo& info, M& value, const char* format = nullptr) {
    const std::string label = fieldLabel(info.name);
    drawPropertyLabel(label.c_str());
    if (info.tip) ImGui::SetItemTooltip("%s", info.tip);
    ImGui::PushID(info.name);
    const bool changed = editWidget(info, value, RowLook{format}, nullptr);
    if (info.tip) ImGui::SetItemTooltip("%s", info.tip);
    ImGui::PopID();
    return changed;
}

/// What the user chose in a row's right-click menu.
enum class RowAsk { None, Reset, Revert };

/**
 * @brief Draw a card row's label. A right click offers Reset to Default and Revert to Prefab.
 *
 * @param label      The text.
 * @param tip        The field's tooltip, or null.
 * @param overridden Whether a prefab instance overrides the field.
 * @param mixed      Whether the field differs across the selection.
 * @return What the user chose in the menu this frame.
 */
RowAsk rowLabel(const char* label, const char* tip, bool overridden, bool mixed);

/**
 * @brief Draw the tooltip for the item just drawn in a card's row. It replaces one that the whole widget set, but not one that a part of it set.
 *
 * @param tip        The field's tooltip, or null.
 * @param overridden Whether a prefab instance overrides the field.
 * @param mixed      Whether the field differs across the selection.
 */
void rowTooltip(const char* tip, bool overridden, bool mixed);

/**
 * @brief Draw a row of three numbers, X, Y and Z, for a value that no reflected field holds directly, such as a rotation as Euler angles.
 *
 * @param label  The row's label.
 * @param tip    The label's tooltip, or null.
 * @param values Edited in place, with no limits. Reset to Default sets them to zero.
 * @param speed  How far one pixel of drag moves a number.
 * @return True on a frame that edits any of the three.
 */
bool drawVec3Control(const char* label, const char* tip, float* values, float speed);

} // namespace Vkm::Engine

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
#include "ui/style/editor_tips.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

class PreviewCache;
class ResourceManager;
class Scene;
class Toasts;

/// How a row shows its value where the type leaves a choice.
enum class Shown : uint8_t { Plain, Slider, Angle };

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
EditedParts editVec2(const FieldInfo& info, glm::vec2& value, const RowLook& look);
EditedParts editVec3(const FieldInfo& info, glm::vec3& value, const RowLook& look);
EditedParts editVec4(const FieldInfo& info, glm::vec4& value, const RowLook& look);
/// Its two ends are marked and edited together: given alone to another entity, one could pass the other there.
bool editRange(const FieldInfo& info, Math::FloatRange& value, const RowLook& look);
bool editCurve(const FieldInfo& info, Math::Curve& value, MixedParts mixed);
bool editGradient(const FieldInfo& info, Math::Gradient& value, MixedParts mixed);

/**
 * @brief Draw a text field.
 *
 * With @p mixed, only Enter gives every selected entity the typed text.
 */
bool editText(std::string& value, MixedParts mixed);

inline constexpr const char* ENTITY_DRAG = "VKM_ENTITY";  ///< The ImGui payload type of a row of the Hierarchy: its EntityId.

/**
 * @brief Draw a combo that picks another entity of the scene.
 *
 * The list names what each entity stands under and the root of its prefab instance, as many can have one name. A row of the Hierarchy can be dropped on it too.
 *
 * @param scene  The scene that holds both entities.
 * @param self   The entity whose card is drawn. The list leaves it out.
 * @param target Written on a pick and on a drop.
 * @return Whether @p target changed.
 */
bool pickEntity(const Scene& scene, EntityId self, EntityId& target);

/**
 * @brief Draw the widget that edits a value of type @p M.
 *
 * A float from 0 to 1 is a slider. A vec3 or a vec4 that is a color (FieldInfo::color) is edited as one: a vec3 as light and a vec4 as one of the game's UI (ColorOf). An angle is stored in radians and shown in degrees.
 *
 * @param info   The field's name, range and tooltip. The range also limits a typed value.
 * @param value  Edited in place.
 * @param look   How to show the value.
 * @param assets Lists assets and entities. Null when @p M is neither an asset handle nor an entity.
 * @return The parts that were edited this frame.
 */
template <typename M>
EditedParts editWidget(const FieldInfo& info, M& value, const RowLook& look, const RowSources* assets) {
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
        const AssetSlot slot{"##v", nullptr, look.mixed};
        return pickAsset(slot, assets->resources, assets->previews, assets->toasts, value);
    } else if constexpr (std::is_same_v<M, EntityId>) {
        return pickEntity(*assets->world, assets->self, value);
    } else {
        static_assert(Reflect::DEPENDENT_FALSE<M>, "no widget edits this type: the card's own does");
        return false;
    }
}

/// What the user chose in a row's right-click menu.
enum class RowAsk { None, Reset, Revert };

/**
 * @brief Draw a card row's label.
 *
 * A right click offers Reset to Default and Revert to Prefab.
 *
 * @param label      The text.
 * @param tip        The field's tooltip, or null.
 * @param overridden Whether a prefab instance overrides the field.
 * @param mixed      Whether the field differs across the selection.
 * @param resets     Whether to offer Reset to Default.
 * @return What the user chose in the menu this frame.
 */
RowAsk rowLabel(const char* label, const char* tip, bool overridden, bool mixed, bool resets = true);

/// Draw the right-click menu of a rowLabel over the item that was drawn last.
RowAsk rowMenu(const char* label, bool overridden, bool resets);

/**
 * @brief Draw the tooltip for the widget just drawn in a card's row.
 *
 * It replaces one that the whole widget set, but not one that a part of it set.
 *
 * @param tip   The field's tooltip, or null.
 * @param mixed Whether the field differs across the selection.
 */
void rowTooltip(const char* tip, bool mixed);

} // namespace Vkm::Engine

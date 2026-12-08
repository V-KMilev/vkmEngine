#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <imgui.h>

#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

CardInfo cardInfo(Tag<Name>) {
    return {"Name", AddSection::Scene, nullptr, EditorIcon::None};
}

CardInfo cardInfo(Tag<Transform>) {
    return {"Transform", AddSection::Scene, "Where it is, how it is turned and its scale", EditorIcon::Move};
}

CardInfo cardInfo(Tag<Hidden>) {
    const char* hint = "Keeps it and everything below out of sight and hearing; it still collides and runs";
    return {"Hidden", AddSection::Scene, hint, EditorIcon::EyeOff};
}

void transformRows(Rows<Transform>& c, EulerCache<EntityId>& euler, EntityId id) {
    const auto axes = [](float speed) {
        return [speed](glm::vec3& value, const FieldInfo&, MixedParts mixed) {
            return vec3Fields(&value.x, {"##v", 0.0f, 0.0f, speed, "%.2f"}, mixed);
        };
    };
    c.rowWith<&Transform::position>(axes(0.1f));
    c.rowWith<&Transform::rotation>([&](glm::quat& rotation, const FieldInfo&, MixedParts mixed) {
        euler.sync(id, rotation);
        if (!vec3Fields(euler.degrees(), {"##v", 0.0f, 0.0f, 0.5f, "%.2f"}, mixed)) return false;
        rotation = euler.toQuat();
        return true;
    });
    c.rowWith<&Transform::scale>(axes(0.01f));
}

void drawCard(Rows<Transform>& c, CardContext& card) {
    transformRows(c, card.memory.transformEuler, card.id);

    const Hierarchy* node = card.scene().tryGet<Hierarchy>(card.id);
    if (node && node->parent()) {
        glm::mat4 worldMat = HierarchyOperations::computeWorldMatrix(card.scene(), card.id);
        glm::vec3 worldPos(worldMat[3]);
        ImGui::TextDisabled("World: (%.1f, %.1f, %.1f)", worldPos.x, worldPos.y, worldPos.z);
    }

    if (card.scene().has<BoneSocket>(card.id)) {
        cardNote(Note::Info, "Its Bone Socket sets it, by its Offset.");
    }
}

VKM_COMPONENT_CARD(Name)
VKM_COMPONENT_CARD(Transform)
VKM_COMPONENT_CARD(Hidden)

} // namespace Vkm::Engine

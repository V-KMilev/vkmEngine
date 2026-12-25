#include "system/ui/ui_hints.h"

#include <string>

#include "ecs/component/ui/ui_hint.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

void showHints(Scene& scene, EntityId hovered) {
    const EntityId hinted = hovered ? HierarchyOperations::findInSelfOrAncestors<UIHint>(scene, hovered) : EntityId{};
    const UIHint*  shown  = hinted ? scene.tryGet<UIHint>(hinted) : nullptr;
    const std::string none;
    scene.forEach<UIHint>([&](EntityId, UIHint& hint) {
        setText(scene, hint.line, shown && shown->line == hint.line ? shown->text : none);
    });
}

} // namespace Vkm::Engine

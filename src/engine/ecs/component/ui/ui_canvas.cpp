#include "ecs/component/ui/ui_canvas.h"

#include <utility>

#include "ecs/scene.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/hierarchy_operations.h"

namespace Vkm::Engine {

bool hasCanvasAncestor(const Scene& scene, EntityId id) {
    const Hierarchy* node = scene.tryGet<Hierarchy>(id);
    if (!node) return false;
    return static_cast<bool>(HierarchyOperations::findInSelfOrAncestors<UICanvas>(scene, node->parent()));
}

// Ordered as UISystem draws: by sortOrder, then by slot.
EntityId topMenu(const Scene& scene) {
    EntityId top;
    int32_t topOrder = 0;
    scene.forEach<UICanvas>([&](EntityId entity, const UICanvas& canvas) {
        if (!canvas.pausesGame || isHidden(scene, entity)) return;
        const bool sameOrder  = canvas.sortOrder == topOrder;
        const bool drawnLater = sameOrder ? entity.slot() > top.slot() : canvas.sortOrder > topOrder;
        if (top && !drawnLater) return;
        top      = entity;
        topOrder = canvas.sortOrder;
    });
    return top;
}

void openMenu(Scene& scene, EntityId menu) {
    UICanvas* canvas     = scene.tryGet<UICanvas>(menu);
    const EntityId under = topMenu(scene);
    if (!canvas || under == menu) return;
    canvas->openedOver = under;
    if (under) setHidden(scene, under, true);
    setHidden(scene, menu, false);
}

void closeMenu(Scene& scene, EntityId menu) {
    UICanvas* canvas = scene.tryGet<UICanvas>(menu);
    if (!canvas) return;
    const EntityId under = std::exchange(canvas->openedOver, EntityId{});
    setHidden(scene, menu, true);
    if (scene.has<UICanvas>(under)) setHidden(scene, under, false);
}

} // namespace Vkm::Engine

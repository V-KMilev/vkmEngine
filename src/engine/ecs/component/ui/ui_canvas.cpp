#include "ecs/component/ui/ui_canvas.h"

#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/hierarchy_operations.h"

namespace Vkm::Engine {

bool hasCanvasAncestor(const Scene& scene, EntityId id) {
    const Hierarchy* node = scene.tryGet<Hierarchy>(id);
    if (!node) return false;
    return static_cast<bool>(HierarchyOperations::findInSelfOrAncestors<UICanvas>(scene, node->parent()));
}

} // namespace Vkm::Engine

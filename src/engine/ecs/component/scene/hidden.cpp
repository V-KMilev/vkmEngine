#include "ecs/component/scene/hidden.h"

#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

void setHidden(Scene& scene, EntityId entity, bool hidden) {
    if (!scene.isAlive(entity)) return;
    if (hidden) scene.getOrAdd<Hidden>(entity);
    else        scene.remove<Hidden>(entity);
}

bool isHidden(const Scene& scene, EntityId entity) {
    return static_cast<bool>(HierarchyOperations::findInSelfOrAncestors<Hidden>(scene, entity));
}

} // namespace Vkm::Engine

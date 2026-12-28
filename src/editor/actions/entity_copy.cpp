#include "actions/entity_copy.h"

#include "ecs/scene.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/camera.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/physics/ragdoll.h"

namespace Vkm::Engine::EditorActions {

void readyCopy(Scene& scene, EntityId root) {
    // Two parts of one instance would have the same uid.
    if (!scene.has<PrefabInstance>(root)) scene.remove<PrefabEntity>(root);
    for (const EntityId id : HierarchyOperations::collectSubtree(scene, root)) {
        if (Camera* camera = scene.tryGet<Camera>(id))          camera->active = false;
        if (Animation* animation = scene.tryGet<Animation>(id)) animation->playing = false;
        if (Ragdoll* ragdoll = scene.tryGet<Ragdoll>(id)) ragdoll->active = false;
        if (!Prefab::isPrefabOwned(scene, id)) scene.remove<PrefabEntity>(id);
    }
}

} // namespace Vkm::Engine::EditorActions

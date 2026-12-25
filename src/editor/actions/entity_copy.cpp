#include "actions/entity_copy.h"

#include <filesystem>
#include <string>
#include <vector>

#include "core/frame_context.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "ecs/scene.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/camera.h"
#include "ecs/hierarchy_operations.h"
#include "io/scene/prefab.h"
#include "ecs/prefab_instances.h"
#include "resource/resource_manager.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/physics/ragdoll.h"

namespace Vkm::Engine::EditorActions {

void readyCopy(Scene& scene, EntityId root) {
    for (const EntityId id : HierarchyOperations::collectSubtree(scene, root)) {
        if (Camera* camera = scene.tryGet<Camera>(id))          camera->active = false;
        if (Animation* animation = scene.tryGet<Animation>(id)) animation->playing = false;
        if (Ragdoll* ragdoll = scene.tryGet<Ragdoll>(id)) ragdoll->active = false;
        // The overrides of an instance inside the copy need its uids. Any other uid would tie the copy to its original's instance.
        const bool inInstance = id != root
            && Prefab::instanceRootOf(scene, HierarchyOperations::parentOf(scene, id));
        if (!inInstance) scene.remove<PrefabEntity>(id);
    }
}

EntityId buildInstance(EditorCoreContext& ec, const PrefabInstance& instance) {
    Scene& scene = ec.frame.scene;
    const EntityId root = scene.createEntity();
    scene.add(root, PrefabInstance{instance});
    if (!Prefab::instantiateInto(scene, ec.frame.resources, instance, root)) {
        // This also destroys what a failed build put under it.
        scene.destroyEntity(root);
        const std::string name = std::filesystem::path(instance.source).filename().string();
        ec.state.shell.toasts.push(ToastKind::Error, "Could not build the instance of '" + name + "'");
        return {};
    }
    return root;
}

} // namespace Vkm::Engine::EditorActions

#include "actions/entity_copy.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "undo/entity_commands.h"
#include "undo/entity_snapshot.h"
#include "core/frame_context.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "ecs/scene.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/hierarchy_operations.h"
#include "io/scene/prefab.h"
#include "ecs/prefab_instances.h"
#include "resource/resource_manager.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/physics/ragdoll.h"

namespace Vkm::Engine::EditorActions {

Transform worldPoseOf(const Scene& scene, EntityId id) {
    if (!scene.has<Transform>(id)) return Transform{};
    return Transform::fromModelMatrix(HierarchyOperations::computeWorldMatrix(scene, id));
}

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

Duplicate placeInstance(
    EditorCoreContext& ec,
    const PrefabInstance& instance,
    const Transform& at,
    EntityId parent,
    const char* label
) {
    Scene& scene = ec.frame.scene;
    const EntityId copy = scene.createEntity();
    scene.add(copy, Transform{at});
    scene.add(copy, PrefabInstance{instance});
    if (!Prefab::instantiateInto(scene, ec.frame.resources, instance, copy)) {
        // This also destroys what a failed build put under it.
        scene.destroyEntity(copy);
        const std::string name = std::filesystem::path(instance.source).filename().string();
        ec.state.shell.toasts.push(ToastKind::Error, "Could not build the instance of '" + name + "'");
        return {};
    }
    if (parent) HierarchyOperations::setParent(scene, copy, parent);
    return {copy, std::make_unique<CreateSubtreeCommand>(SubtreeSnapshot::capture(scene, copy), label)};
}

} // namespace Vkm::Engine::EditorActions

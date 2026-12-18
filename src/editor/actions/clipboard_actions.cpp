#include "actions/clipboard_actions.h"

#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "actions/copy_parent.h"
#include "actions/edit_actions.h"
#include "actions/entity_copy.h"
#include "core/frame_context.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "entity_clipboard.h"
#include "io/scene/component_serializer.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_components.h"
#include "resource/resource_manager.h"
#include "undo/composite_command.h"
#include "undo/entity_commands.h"
#include "undo/entity_snapshot.h"

namespace Vkm::Engine::EditorActions {

namespace {

// The inside of a prefab instance is left out, because its file builds it again.
void listSubtree(const Scene& scene, EntityId root, std::vector<EntityId>& out) {
    const size_t first = out.size();
    out.push_back(root);
    for (size_t i = first; i < out.size(); ++i) {
        if (scene.has<PrefabInstance>(out[i])) continue;
        HierarchyOperations::forEachChild(scene, out[i], [&](EntityId child) { out.push_back(child); });
    }
}

} // namespace

void copySelection(EditorCoreContext& ec) {
    const Scene& scene = ec.frame.scene;
    EditorState& state = ec.state;
    auto clip = std::make_shared<EntityClipboard>();
    clip->world = scene.epoch();
    std::vector<EntityId> listed;
    for (EntityId id : state.document.selection.entities()) {
        if (!scene.isAlive(id) || hasSelectedAncestor(scene, state, id)) continue;
        clip->roots.emplace_back(listed.size(), HierarchyOperations::parentOf(scene, id));
        listSubtree(scene, id, listed);
    }
    if (clip->roots.empty()) return;

    // Written together, so that a reference from one copied entity to another is kept.
    nlohmann::json entities = Prefab::writeEntities(scene, listed, ec.frame.resources);
    for (const auto& [place, parent] : clip->roots) {
        const EntityId root = listed[place];
        if (!scene.has<Transform>(root)) continue;
        entities[place]["components"][sceneKey<Transform>()] = ComponentSerializer::save(
            worldPoseOf(scene, root)
        );
    }
    clip->entities              = entities.dump();
    state.shell.entityClipboard = std::move(clip);
}

void cutSelection(EditorCoreContext& ec) {
    copySelection(ec);
    deleteSelection(ec.frame.scene, ec.state);
}

void paste(EditorCoreContext& ec) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    EditorState& state = ec.state;
    // Holds its own reference, so that nothing below can free the clipboard.
    const std::shared_ptr<const EntityClipboard> clip = state.shell.entityClipboard;
    if (!clip || clip->roots.empty()) return;

    const nlohmann::json entities = nlohmann::json::parse(clip->entities);
    std::vector<EntityId> made(entities.size());
    for (EntityId& entity : made) entity = scene.createEntity();
    if (!Prefab::buildEntities(scene, resources, entities, made, "the clipboard")) {
        for (auto it = made.rbegin(); it != made.rend(); ++it) {
            if (scene.isAlive(*it)) scene.destroyEntity(*it);
        }
        state.shell.toasts.push(ToastKind::Error, "Could not paste");
        return;
    }

    const bool sameWorld = clip->world == scene.epoch();
    auto batch = std::make_unique<CompositeCommand>("Paste");
    std::vector<EntityId> pasted;
    for (const auto& [place, wasUnder] : clip->roots) {
        const EntityId root   = made[place];
        const EntityId parent = sameWorld ? copyParent(scene, wasUnder) : EntityId{};
        if (Transform* pose = scene.tryGet<Transform>(root)) {
            const glm::mat4 world = Transform::computeModelMatrix(*pose);
            *pose = HierarchyOperations::localTransformUnder(scene, parent, world);
        }
        if (parent) HierarchyOperations::setParent(scene, root, parent);
        readyCopy(scene, root);
        batch->add(
            std::make_unique<CreateSubtreeCommand>(SubtreeSnapshot::capture(scene, root), "Paste Entity")
        );
        pasted.push_back(root);
    }

    state.document.commands.push(std::move(batch));
    state.document.selection.select(pasted.front());
    for (size_t i = 1; i < pasted.size(); ++i) state.document.selection.add(pasted[i]);
}

} // namespace Vkm::Engine::EditorActions

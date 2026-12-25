#define VKM_LOG_CATEGORY "EDITOR"

#include "undo/entity_commands.h"

#include <string>

#include "vkm_log/assert.h"

#include "ecs/scene.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "editor_state.h"
#include "entity_labels.h"
#include "io/scene/prefab.h"

namespace Vkm::Engine {

namespace {

constexpr const char* TAKEN   = "another entity holds its slot";
constexpr const char* GONE    = "its entity is gone";
constexpr const char* REBUILT = "its prefab has put it back";

bool destroyCaptured(Scene& scene, EditorState& state, SubtreeSnapshot& snap, const char* label) {
    VKM_ASSERT(!snap.entities.empty(), "'%s' holds no subtree: a step is made of a live entity", label);
    if (!scene.isAlive(snap.root())) {
        skipStep(state, label, GONE);
        return false;
    }
    // Captured again, because an instance that was built again since may have an entity that a later step names.
    snap = SubtreeSnapshot::capture(scene, snap.root());
    scene.destroyEntity(snap.root());
    return true;
}

// A part of an instance that was deleted, and then built again with the rest of it.
bool isRebuilt(const Scene& scene, const SubtreeSnapshot& snap) {
    const PrefabEntity* part = snap.values.tryGet<PrefabEntity>(0);
    if (!part || !snap.rootParent) return false;
    // The part that it stood under can be gone with the last build, and another in its place.
    if (!scene.isAlive(snap.rootParent)) return part->uid != PrefabEntity::ROOT;
    const EntityId instance = Prefab::instanceRootOf(scene, snap.rootParent);
    // Saved as another prefab since, it can have given the uid to another part.
    if (!instance || scene.get<PrefabInstance>(instance).source != snap.prefab) return false;
    return Prefab::builtSlotsOf(scene, instance).count(part->uid) > 0;
}

// The scene stores nothing that stands inside an instance, so what came back there and is not in the prefab is in no file.
void markNotInPrefab(Scene& scene, EditorState& state, const SubtreeSnapshot& back) {
    const EntityId root  = back.root();
    const EntityId owner = Prefab::instanceRootOf(scene, HierarchyOperations::parentOf(scene, root));
    if (!owner) return;
    const std::string& prefab = scene.get<PrefabInstance>(owner).source;
    const PrefabEntity* part  = scene.tryGet<PrefabEntity>(root);
    // An instance is a part of no other, and its root has a uid that every prefab has.
    const bool nested = scene.has<PrefabInstance>(root);
    const bool ofIt   = part && !nested && back.prefab == prefab;
    // While the file cannot be read, nothing tells what it has.
    if (ofIt && (!Prefab::document(prefab) || Prefab::definesEntity(prefab, part->uid))) return;

    // Without a uid its card says that it was added, and an edit of it makes no override.
    for (const EntityId id : back.entities) {
        if (Prefab::instanceRootOf(scene, id) == owner) scene.remove<PrefabEntity>(id);
    }
    const std::string message = std::string("'") + entityName(scene, root).buf
        + "' is not in the prefab, so the scene does not store it - "
        + (nested ? "move it out of the instance" : "use Apply to Prefab") + " to keep it";
    state.shell.toasts.push(ToastKind::Warning, message);
}

bool bringBack(Scene& scene, EditorState& state, const SubtreeSnapshot& snap, const char* label) {
    const bool rebuilt = isRebuilt(scene, snap);
    if (rebuilt || !snap.apply(scene)) {
        skipStep(state, label, rebuilt ? REBUILT : TAKEN);
        return false;
    }
    markNotInPrefab(scene, state, snap);
    return true;
}

} // namespace

void SubtreeReplaceCommand::swap(
    Scene& scene,
    EditorState& state,
    SubtreeSnapshot& from,
    SubtreeSnapshot& to
) {
    VKM_ASSERT(!to.entities.empty(), "'%s' holds no subtree: a step is made of a live entity", label());
    if (destroyCaptured(scene, state, from, label())) bringBack(scene, state, to, label());
}

bool SubtreeReplaceCommand::restoresBuild(EntityId entity) const {
    return m_before.root() == entity && !m_before.values.tryGet<PrefabInstance>(0);
}

void DestroySubtreeCommand::redo(Scene& scene, EditorState& state) {
    destroyCaptured(scene, state, m_snap, label());
}

void CreateSubtreeCommand::redo(Scene& scene, EditorState& state) {
    if (bringBack(scene, state, m_snap, label())) state.document.selection.select(m_snap.root());
}

void CreateSubtreeCommand::undo(Scene& scene, EditorState& state) {
    destroyCaptured(scene, state, m_snap, label());
}

void DestroySubtreeCommand::undo(Scene& scene, EditorState& state) {
    if (!bringBack(scene, state, m_snap, label())) return;
    if (m_snap.contains(m_priorSelection)) state.document.selection.select(m_priorSelection);
}

namespace {

void applyReparent(Scene& scene, EditorState& state, const char* label, EntityId child, const Placement& to) {
    if (!scene.isAlive(child)) return skipStep(state, label, GONE);
    const EntityId parent = to.place.parent;
    if (parent) {
        if (!scene.isAlive(parent)) return skipStep(state, label, "its parent is gone");
        HierarchyOperations::setParent(scene, child, parent, siblingUnder(scene, parent, to.place.next));
    } else {
        HierarchyOperations::removeFromParent(scene, child);
    }
    if (Transform* at = scene.tryGet<Transform>(child)) *at = to.local;
}

} // namespace

void ReparentCommand::redo(Scene& scene, EditorState& state) {
    applyReparent(scene, state, m_label, m_child, m_after);
}

void ReparentCommand::undo(Scene& scene, EditorState& state) {
    applyReparent(scene, state, m_label, m_child, m_before);
}

} // namespace Vkm::Engine

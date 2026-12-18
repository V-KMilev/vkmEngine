#define VKM_LOG_CATEGORY "EDITOR"

#include "undo/entity_commands.h"

#include "vkm_log/assert.h"

#include "ecs/scene.h"
#include "ecs/hierarchy_operations.h"
#include "editor_state.h"

namespace Vkm::Engine {

namespace {

constexpr const char* TAKEN = "another entity holds its slot";
constexpr const char* GONE  = "its entity is gone";

void destroyCaptured(Scene& scene, EditorState& state, const SubtreeSnapshot& snap, const char* label) {
    VKM_ASSERT(!snap.entities.empty(), "'%s' holds no subtree: a step is made of a live entity", label);
    if (!scene.isAlive(snap.root())) return skipStep(state, label, GONE);
    scene.destroyEntity(snap.root());
}

bool bringBack(Scene& scene, EditorState& state, const SubtreeSnapshot& snap, const char* label) {
    if (snap.apply(scene)) return true;
    skipStep(state, label, TAKEN);
    return false;
}

} // namespace

void SubtreeReplaceCommand::swap(
    Scene& scene,
    EditorState& state,
    SubtreeSnapshot& from,
    SubtreeSnapshot& to
) {
    VKM_ASSERT(!to.entities.empty(), "'%s' holds no subtree: a step is made of a live entity", label());
    if (!scene.isAlive(from.root())) return skipStep(state, label(), GONE);
    scene.destroyEntity(from.root());
    bringBack(scene, state, to, label());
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

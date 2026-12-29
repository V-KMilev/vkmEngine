#include "actions/transform_drag.h"

#include <memory>

#include "actions/edit_actions.h"
#include "ecs/scene.h"
#include "editor_state.h"
#include "system/physics/authoring/collider_fit.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"

namespace Vkm::Engine {

void TransformDrag::copySelection(EditorCoreContext& ec) {
    CommandStack& history = ec.state.document.commands;
    m_copy.tried     = true;
    m_copy.active    = ec.state.document.selection.active();
    m_copy.originals = ec.state.document.selection.entities();
    // Not the depth, which stays the same when a push onto a full history drops the oldest step.
    const uint64_t before = history.revision();
    EditorActions::duplicateSelection(ec, true);
    m_copy.made = history.revision() != before;
}

void TransformDrag::begin(const EditorCoreContext& ec, EntityId eye, bool scales) {
    const Scene& scene = ec.world();
    m_dragged.clear();
    for (const EntityId id : EditorActions::selectedRoots(scene, ec.state)) {
        const Transform* start = scene.tryGet<Transform>(id);
        if (!start || id == eye) continue;
        const Collider* collider = scales ? scene.tryGet<Collider>(id) : nullptr;
        m_dragged.push_back({id, *start, collider ? std::optional<Collider>(*collider) : std::nullopt});
    }
    m_active = true;
    // The copy that Alt makes has opened one, and the drag is part of its step.
    CommandStack& history = ec.state.document.commands;
    if (!history.inGesture()) history.beginGesture();
}

void TransformDrag::place(EditorCoreContext& ec, const Dragged& dragged, const Transform& now) const {
    Scene& scene    = ec.frame.scene;
    Transform* pose = scene.tryGet<Transform>(dragged.id);
    if (!pose) return;
    *pose = now;
    Collider* live = dragged.collider ? scene.tryGet<Collider>(dragged.id) : nullptr;
    if (live) live->parts = rescaleParts(dragged.collider->parts, dragged.start.scale, now.scale);
}

void TransformDrag::finish(EditorCoreContext& ec) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    const char* label = m_dragged.size() > 1 ? "Transform Selection" : "Transform";
    // Only a step with the label of the one that made the copies merges into it.
    if (m_copy.made) label = ec.state.document.commands.undoLabel();
    auto batch = std::make_unique<CompositeCommand>(label);
    for (const Dragged& dragged : m_dragged) {
        const Transform* after = scene.tryGet<Transform>(dragged.id);
        if (!after) continue;
        const Transform& before = dragged.start;
        const bool rescaled     = before.scale != after->scale;
        if (before.position == after->position && before.rotation == after->rotation && !rescaled) continue;
        const ComponentEdit<Transform> edit{scene, resources, dragged.id, before, *after, "Transform"};
        const bool carries = rescaled && dragged.collider && scene.has<Collider>(dragged.id);
        batch->add(carries ? scaledStep(edit, *dragged.collider) : editStep(edit));
    }
    const bool moved = !batch->empty();
    if (moved) ec.state.document.commands.push(std::move(batch));
    if (m_copy.made && !moved) retractCopy(ec);
    m_dragged.clear();
    m_active = false;
}

void TransformDrag::retractCopy(EditorCoreContext& ec) const {
    EditorState& state = ec.state;
    // Retracted and not undone, so that no redo brings the copy back.
    state.document.commands.retract(ec.frame.scene, state);
    state.document.selection.select(m_copy.active);
    for (const EntityId id : m_copy.originals) {
        if (id != m_copy.active && ec.world().isAlive(id)) state.document.selection.add(id);
    }
    state.document.selection.makeActive(m_copy.active);
}

} // namespace Vkm::Engine

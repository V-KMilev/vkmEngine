#include "actions/edit_actions.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "undo/component_edit.h"
#include "undo/command_stack.h"
#include "undo/entity_commands.h"
#include "undo/entity_snapshot.h"
#include "undo/composite_command.h"
#include "undo/component_commands.h"
#include "core/frame_context.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "view/view_framing.h"
#include "view/view_placement.h"
#include "undo/prefab_overrides.h"
#include "actions/copy_parent.h"
#include "actions/prefab_actions.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/hierarchy_operations.h"
#include "io/scene/prefab.h"
#include "ecs/prefab_instances.h"
#include "resource/resource_manager.h"
#include "actions/entity_copy.h"

namespace Vkm::Engine::EditorActions {

namespace {

bool refusedMove(const Scene& scene, EditorState& state, EntityId child, EntityId parent) {
    const char* refused = nullptr;
    const EntityId owningInstance = Prefab::instanceRootOf(scene, child);
    // setParent refuses a cycle too, but the rest of the move would still push a step.
    if (child == parent || HierarchyOperations::isAncestorOf(scene, child, parent)) {
        refused = "An entity cannot be moved under itself or one of its own descendants";
    } else if (refusesNewChild(scene, parent)) {
        refused =
            "A prefab instance is built from its prefab - an entity "
            "moved into one is not saved with the scene";
    } else if (owningInstance && owningInstance != child) {
        refused = "This entity belongs to a prefab - move the instance root, or Unpack it first";
    }
    if (refused) state.shell.toasts.push(ToastKind::Warning, refused);
    return refused != nullptr;
}

HierarchyPlace placeOf(const Scene& scene, EntityId entity) {
    const Hierarchy* node = scene.tryGet<Hierarchy>(entity);
    return node ? HierarchyPlace{node->parent(), node->nextSibling()} : HierarchyPlace{};
}

// A dead parent means the top of the scene, and a sibling that is not a child of the parent means last.
HierarchyPlace placeFor(const Scene& scene, const HierarchyPlace& wanted) {
    if (!wanted.parent || !scene.isAlive(wanted.parent)) return {};
    const Hierarchy* beside = scene.tryGet<Hierarchy>(wanted.next);
    const bool inside = beside && beside->parent() == wanted.parent;
    return {wanted.parent, inside ? wanted.next : EntityId{}};
}

// Moves the child to a place from placeFor(), and keeps its world pose.
std::unique_ptr<Command> moveTo(
    Scene& scene,
    EntityId child,
    const HierarchyPlace& target,
    const char* label
) {
    const HierarchyPlace from = placeOf(scene, child);
    Transform* local = scene.tryGet<Transform>(child);
    const Transform before = local ? *local : Transform{};
    if (target.parent) HierarchyOperations::setParent(scene, child, target.parent, target.next);
    else               HierarchyOperations::removeFromParent(scene, child);
    if (local) *local = HierarchyOperations::localTransformUnder(scene, target.parent, before, from.parent);

    const Placement was{from, before};
    const Placement now{target, local ? *local : before};
    return std::make_unique<ReparentCommand>(child, was, now, label);
}

// A UI element with no canvas above it is not drawn.
void warnIfNoCanvas(const Scene& scene, EditorState& state, EntityId entity) {
    if (!scene.has<UIElement>(entity) || hasCanvasAncestor(scene, entity)) return;
    const char* message =
        "UI elements are drawn by the canvas above them - this one has "
        "no canvas ancestor now, so it will not appear";
    state.shell.toasts.push(ToastKind::Warning, message);
}

} // namespace

void reparent(
    EditorCoreContext& ec,
    const std::vector<EntityId>& children,
    const HierarchyPlace& to,
    const char* label
) {
    Scene& scene = ec.frame.scene;
    EditorState& state = ec.state;
    for (const EntityId child : children) {
        if (!scene.isAlive(child) || refusedMove(scene, state, child, to.parent)) return;
    }

    HierarchyPlace target = placeFor(scene, to);
    const auto moves = [&](EntityId id) {
        return std::find(children.begin(), children.end(), id) != children.end();
    };
    while (target.next && moves(target.next)) target.next = placeOf(scene, target.next).next;

    auto step = std::make_unique<CompositeCommand>(label);
    // From the last to the first, so that each goes in front of the one after it.
    for (auto child = children.rbegin(); child != children.rend(); ++child) {
        const HierarchyPlace from = placeOf(scene, *child);
        // Roots have no order.
        const bool there = from.parent == target.parent && (from.next == target.next || !target.parent);
        if (!there) step->add(moveTo(scene, *child, target, label));
        if (target.parent) target.next = *child;
    }
    if (step->empty()) return;
    state.document.commands.push(std::move(step));
    for (const EntityId child : children) warnIfNoCanvas(scene, state, child);
}

namespace {

glm::vec3 besideThem(const EditorCoreContext& ec, const std::vector<EntityId>& sources) {
    Math::AABB box = Math::AABB::empty();
    for (const EntityId source : sources) {
        box.expand(ViewFraming::subtreeBox(ec.frame.scene, ec.frame.resources, source));
    }
    const float width = box.valid() ? box.max.x - box.min.x : 0.0f;
    return glm::vec3(width > 0.0f ? width : ec.state.person.prefs.snapTranslate, 0.0f, 0.0f);
}

struct Duplicate {
    EntityId                 entity;
    std::unique_ptr<Command> step;
};

Duplicate duplicateOne(EditorCoreContext& ec, EntityId source, const glm::vec3& away) {
    Scene& scene = ec.frame.scene;
    // When copyParent() refuses the source's parent, the copy goes to the top with the source's world pose.
    const EntityId wasUnder = HierarchyOperations::parentOf(scene, source);
    const EntityId parent   = copyParent(scene, wasUnder);
    const Transform* pose = scene.tryGet<Transform>(source);
    Transform at = HierarchyOperations::localTransformUnder(scene, parent, pose ? *pose : Transform{}, wasUnder);
    at.position += glm::vec3(HierarchyOperations::spaceOf(scene, parent).fromWorld * glm::vec4(away, 0.0f));
    const auto made = [&](EntityId copy) {
        SubtreeSnapshot placed = SubtreeSnapshot::capture(scene, copy);
        return Duplicate{copy, std::make_unique<CreateSubtreeCommand>(std::move(placed), "Duplicate Entity")};
    };
    if (const PrefabInstance* sourceInstance = scene.tryGet<PrefabInstance>(source)) {
        const PrefabInstance instance = *sourceInstance;
        const EntityId copy = buildInstance(ec, instance);
        if (!copy) return {};
        scene.get<Transform>(copy) = at;
        if (parent) HierarchyOperations::setParent(scene, copy, parent);
        return made(copy);
    }

    SubtreeSnapshot snap = SubtreeSnapshot::capture(scene, source);
    if (snap.entities.empty()) return {};

    // The poses below the root are relative to it.
    if (Transform* rootPose = snap.values.tryGet<Transform>(0)) *rootPose = at;
    if (parent != wasUnder) {
        snap.rootParent = {};
        snap.rootNext   = {};
    }

    const EntityId copy = snap.applyCopy(scene);
    if (!copy) return {};
    readyCopy(scene, copy);
    return made(copy);
}
} // namespace

void duplicateSelection(EditorCoreContext& ec, bool inPlace) {
    Scene& scene = ec.frame.scene;
    EditorState& state = ec.state;
    const std::vector<EntityId> sources = selectedRoots(scene, state);
    const glm::vec3 away = inPlace ? glm::vec3(0.0f) : besideThem(ec, sources);
    const EntityId active = state.document.selection.active();
    EntityId activeCopy{};
    auto batch = std::make_unique<CompositeCommand>("Duplicate");
    std::vector<EntityId> clones;
    clones.reserve(sources.size());
    for (EntityId src : sources) {
        Duplicate copy = duplicateOne(ec, src, away);
        if (!copy.entity) continue;
        if (src == active) activeCopy = copy.entity;
        batch->add(std::move(copy.step));
        clones.push_back(copy.entity);
    }
    if (clones.empty()) return;

    state.document.commands.push(std::move(batch));

    // A gizmo that is held on the active entity stays on its copy.
    state.document.selection.select(clones.front());
    for (size_t i = 1; i < clones.size(); ++i) state.document.selection.add(clones[i]);
    state.document.selection.makeActive(activeCopy ? activeCopy : clones.front());
}

bool hasSelectedAncestor(const Scene& scene, const EditorState& state, EntityId id) {
    bool found = false;
    HierarchyOperations::forSelfAndAncestors(scene, id, [&](EntityId at) {
        found = at != id && state.document.selection.contains(at);
        return !found;
    });
    return found;
}

std::vector<EntityId> selectedRoots(const Scene& scene, const EditorState& state) {
    // The last one is the next to look at, so each level goes in reversed.
    std::vector<EntityId> pending;
    scene.forEachEntity([&](EntityId id) {
        if (!HierarchyOperations::parentOf(scene, id)) pending.push_back(id);
    });
    std::reverse(pending.begin(), pending.end());

    std::vector<EntityId> roots;
    while (!pending.empty()) {
        const EntityId at = pending.back();
        pending.pop_back();
        if (state.document.selection.contains(at)) {
            roots.push_back(at);
            continue;
        }
        const auto level = static_cast<std::ptrdiff_t>(pending.size());
        HierarchyOperations::forEachChild(scene, at, [&](EntityId child) { pending.push_back(child); });
        std::reverse(pending.begin() + level, pending.end());
    }
    return roots;
}

namespace {

void warnDeleteInsideInstance(const Scene& scene, EditorState& state, EntityId entity) {
    if (!Prefab::isInsideInstance(scene, entity)) return;
    const char* message =
        "This entity belongs to a prefab - it comes back on the next load unless you use Apply to Prefab";
    state.shell.toasts.push(ToastKind::Warning, message);
}

void deleteRoots(Scene& scene, EditorState& state, const std::vector<EntityId>& roots) {
    const EntityId priorSel = state.document.selection.active();
    auto batch = std::make_unique<CompositeCommand>("Delete");
    for (const EntityId id : roots) {
        warnDeleteInsideInstance(scene, state, id);
        SubtreeSnapshot snap = SubtreeSnapshot::extract(scene, id);
        batch->add(std::make_unique<DestroySubtreeCommand>(std::move(snap), priorSel, "Delete"));
    }
    if (!batch->empty()) state.document.commands.push(std::move(batch));
}

// None of the roots may be an ancestor of another.
EntityId groupRoots(Scene& scene, EditorState& state, const std::vector<EntityId>& roots) {
    if (roots.empty()) return {};

    EntityId parent = HierarchyOperations::parentOf(scene, roots.front());
    for (const EntityId root : roots) {
        if (HierarchyOperations::parentOf(scene, root) != parent) parent = {};
    }

    glm::vec3 low(std::numeric_limits<float>::max());
    glm::vec3 high(std::numeric_limits<float>::lowest());
    for (const EntityId root : roots) {
        const glm::vec3 at(HierarchyOperations::computeWorldMatrix(scene, root)[3]);
        low  = glm::min(low, at);
        high = glm::max(high, at);
    }
    const glm::vec3 middle   = (low + high) * 0.5f;
    const glm::mat4 toParent = HierarchyOperations::spaceOf(scene, parent).fromWorld;
    Transform placed;
    placed.position = glm::vec3(toParent * glm::vec4(middle, 1.0f));

    const EntityId group = scene.createEntity();
    scene.add(group, placed);
    scene.add(group, makeName("Group"));
    if (parent) HierarchyOperations::setParent(scene, group, parent);
    auto step = std::make_unique<CompositeCommand>("Group");
    step->add(std::make_unique<CreateSubtreeCommand>(SubtreeSnapshot::capture(scene, group), "Group"));

    for (const EntityId root : roots) step->add(moveTo(scene, root, {group, {}}, "Group"));
    state.document.commands.push(std::move(step));
    return group;
}

} // namespace

void groupSelection(Scene& scene, EditorState& state) {
    const std::vector<EntityId> roots = selectedRoots(scene, state);
    // The scene does not save the inside of a prefab instance, so a group there would be gone at the next load.
    for (const EntityId root : roots) {
        const EntityId owner  = Prefab::instanceRootOf(scene, root);
        const Hierarchy* node = scene.tryGet<Hierarchy>(root);
        if ((owner && owner != root) || (node && refusesNewChild(scene, node->parent()))) {
            const char* message = "This entity belongs to a prefab - group the instance root, or Unpack it first";
            state.shell.toasts.push(ToastKind::Warning, message);
            return;
        }
    }
    if (const EntityId group = groupRoots(scene, state, roots)) state.document.selection.select(group);
}

void deleteSelection(Scene& scene, EditorState& state) {
    deleteRoots(scene, state, selectedRoots(scene, state));
    state.document.selection.clear();
}

void selectAll(const Scene& scene, EditorState& state) {
    const EntityId active = state.document.selection.active();
    state.document.selection.clear();
    scene.forEachEntity([&](EntityId id) { state.document.selection.add(id); });
    if (scene.isAlive(active)) state.document.selection.makeActive(active);
}

void deleteEntity(Scene& scene, EditorState& state, EntityId entity) {
    deleteRoots(scene, state, {entity});
}

void alignWithView(EditorCoreContext& ec) {
    const Scene& scene = ec.world();
    const EditorState& state = ec.state;
    const EntityId id = state.document.selection.active();
    if (!scene.isAlive(id) || !scene.has<Transform>(id) || !state.shell.viewAim.known) return;

    const EntityId under = HierarchyOperations::parentOf(scene, id);
    const HierarchyOperations::Space parent = HierarchyOperations::spaceOf(scene, under);
    EditScope<Transform> pose(ec, id, "Align With View");
    pose->position = glm::vec3(parent.fromWorld * glm::vec4(state.shell.viewAim.ray.origin, 1.0f));
    pose->rotation = glm::normalize(
        glm::inverse(Math::worldRotationOf(parent.toWorld)) * state.shell.viewAim.rotation
    );
}

void dropToGround(EditorCoreContext& ec) {
    Scene& scene = ec.frame.scene;
    ResourceManager& resources = ec.frame.resources;
    EditorState& state = ec.state;
    // The lowest goes first, so that an entity stacked on another lands where that one comes to rest.
    std::vector<std::pair<float, EntityId>> falling;
    for (const EntityId id : selectedRoots(scene, state)) {
        if (!scene.has<Transform>(id)) continue;
        falling.emplace_back(HierarchyOperations::computeWorldMatrix(scene, id)[3].y, id);
    }
    std::sort(falling.begin(), falling.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    auto batch = std::make_unique<CompositeCommand>("Drop to Ground");
    size_t floating = 0;
    for (const auto& entry : falling) {
        const EntityId id = entry.second;

        const std::optional<float> drop = ViewPlacement::dropBelow(scene, resources, id);
        if (!drop) {
            ++floating;
            continue;
        }
        if (*drop == 0.0f) continue;

        Transform& local = scene.get<Transform>(id);
        const Transform before = local;
        const EntityId under = HierarchyOperations::parentOf(scene, id);
        const glm::mat4 toParent = HierarchyOperations::spaceOf(scene, under).fromWorld;
        local.position += glm::vec3(toParent * glm::vec4(0.0f, -*drop, 0.0f, 0.0f));
        batch->add(editStep<Transform>({scene, resources, id, before, local, "Drop to Ground"}));
    }
    if (!batch->empty()) state.document.commands.push(std::move(batch));
    if (floating > 0) state.shell.toasts.push(ToastKind::Warning, "Nothing below to drop onto");
}

void undo(EditorCoreContext& ec) {
    stepHistory(ec, &CommandStack::undo);
}

void redo(EditorCoreContext& ec) {
    stepHistory(ec, &CommandStack::redo);
}

} // namespace Vkm::Engine::EditorActions

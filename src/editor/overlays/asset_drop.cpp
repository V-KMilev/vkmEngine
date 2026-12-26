#include "overlays/asset_drop.h"

#include <optional>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "base/math/ray.h"
#include "core/frame_context.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "core/frame/visibility.h"

#include "actions/asset_actions.h"
#include "actions/create_entity.h"
#include "actions/prefab_actions.h"
#include "editor_state.h"
#include "overlays/viewport_projection.h"
#include "ui/asset/asset_drag.h"
#include "ui/editor_context.h"
#include "view/view_placement.h"

namespace Vkm::Engine::EditorActions {

namespace {

void dropAsset(EditorContext& ec, const AssetDrag& drag, const ViewAim& aim) {
    const Scene& scene = ec.world();
    const auto surface = ViewPlacement::firstSurface(scene, ec.frame.resources, aim.ray);
    const EntityId hit = surface ? surface->entity : EntityId{};
    // The entity that takes the asset may be above the one that is hit. A mesh that is dropped on another becomes a new entity and does not replace it.
    EntityId target{};
    if (hit && drag.type != AssetType::Mesh) {
        HierarchyOperations::forSelfAndAncestors(scene, hit, [&](EntityId at) {
            if (assignsTo(drag.type, scene, at)) target = at;
            return !target;
        });
    }
    if (target) {
        if (!ImGui::AcceptDragDropPayload(ASSET_DRAG)) return;
        assignAsset(ec, target, drag.type, drag.key);
        ec.state.document.selection.select(target);
    } else if (makesEntity(drag.type) && ImGui::AcceptDragDropPayload(ASSET_DRAG)) {
        placeAsset(ec, drag.type, drag.key, aim);
    }
}

} // namespace

void acceptViewportDrop(EditorContext& ec) {
    const ImVec2 min = ec.viewportPos;
    const ImRect rect(min, ImVec2(min.x + ec.viewportSize.x, min.y + ec.viewportSize.y));
    if (!ImGui::BeginDragDropTargetCustom(rect, ImGui::GetID("##AssetDrop"))) return;

    const Visibility* seen = ec.frame.visibility;
    if (seen && seen->hasCamera) {
        const ViewAim& view = ec.state.shell.viewAim;
        const Math::Ray ray = viewportRay(
            seen->camera.invView,
            seen->camera.invProjection,
            ImGui::GetMousePos(),
            min,
            ec.viewportSize
        );
        const ViewAim underCursor{ray, view.rotation, view.focus, true};
        // Looked at first, so that a drag that could do nothing here is not accepted.
        if (const std::optional<std::string> prefab = peekPrefabDrag()) {
            if (ImGui::AcceptDragDropPayload(PREFAB_DRAG)) placePrefab(ec, *prefab, underCursor);
        } else if (const std::optional<AssetDrag> drag = peekAssetDrag()) {
            dropAsset(ec, *drag, underCursor);
        }
    }
    ImGui::EndDragDropTarget();
}

void acceptAssetOn(EditorCoreContext& ec, EntityId entity) {
    // Looked at first, so that a kind that this entity does not take does not light up the row.
    const std::optional<AssetDrag> drag = peekAssetDrag();
    if (!drag) return;
    if (!assignsTo(drag->type, ec.world(), entity)) return;
    if (ImGui::AcceptDragDropPayload(ASSET_DRAG)) {
        assignAsset(ec, entity, drag->type, drag->key);
        ec.state.document.selection.select(entity);
    }
}

void acceptAssetCreate(EditorCoreContext& ec) {
    const ViewAim& aim = ec.state.shell.viewAim;
    if (const std::optional<std::string> prefab = peekPrefabDrag()) {
        if (ImGui::AcceptDragDropPayload(PREFAB_DRAG)) placePrefab(ec, *prefab, aim);
        return;
    }
    // Looked at first, so that a drag that makes no entity is not accepted.
    const std::optional<AssetDrag> drag = peekAssetDrag();
    if (!drag || !EditorActions::makesEntity(drag->type) || !ImGui::AcceptDragDropPayload(ASSET_DRAG)) return;
    placeAsset(ec, drag->type, drag->key, aim);
}

} // namespace Vkm::Engine::EditorActions

#include "overlays/asset_drop.h"

#include <optional>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>
#include <glm/glm.hpp>

#include "base/math/ray.h"
#include "core/frame_context.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/render/mesh.h"
#include "resource/resource_manager.h"
#include "core/frame/visibility.h"

#include "actions/create_entity.h"
#include "actions/prefab_actions.h"
#include "editor_state.h"
#include "overlays/viewport_projection.h"
#include "ui/asset/asset_drag.h"
#include "ui/editor_context.h"
#include "undo/component_edit.h"
#include "view/view_placement.h"

namespace Vkm::Engine::EditorActions {

namespace {

bool meshTarget(const Scene& scene, EntityId id) { return scene.has<Mesh>(id); }

void assignMaterial(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Mesh>(ec, id, "Assign Material")->material = MaterialHandle{key};
}

void assignMesh(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Mesh>(ec, id, "Assign Mesh")->mesh = MeshHandle{key};
}

bool animatorTarget(const Scene& scene, EntityId id) { return scene.has<Animator>(id); }

void assignSkeleton(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Animator>(ec, id, "Assign Skeleton")->skeleton = SkeletonHandle{key};
}

void assignClip(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Animator> animator(ec, id, "Assign Clip");
    animator->clip = AnimationClipHandle{key};
    // Not with crossFadeTo(), because the editor does not advance the clock that a blend runs on.
    animator->time = 0.0f;
}

bool audioTarget(const Scene& scene, EntityId id) { return scene.has<AudioSource>(id); }

bool terrainTarget(const Scene& scene, EntityId id) { return scene.has<Terrain>(id); }

void assignTerrain(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<Terrain>(ec, id, "Assign Terrain")->terrain = TerrainHandle{key};
}

void assignSound(EditorCoreContext& ec, EntityId id, StorageIndex key) {
    EditScope<AudioSource>(ec, id, "Assign Sound")->clip = AudioClipHandle{key};
}

struct Assignment {
    AssetType type;
    bool (*target)(const Scene&, EntityId);
    void (*assign)(EditorCoreContext&, EntityId, StorageIndex);
};

constexpr Assignment ASSIGNMENTS[] = {
    {AssetType::Material,      &meshTarget,     &assignMaterial},
    {AssetType::Mesh,          &meshTarget,     &assignMesh},
    {AssetType::Skeleton,      &animatorTarget, &assignSkeleton},
    {AssetType::AnimationClip, &animatorTarget, &assignClip},
    {AssetType::AudioClip,     &audioTarget,    &assignSound},
    {AssetType::Terrain,       &terrainTarget,  &assignTerrain},
};

const Assignment* assignmentOf(AssetType type) {
    for (const Assignment& given : ASSIGNMENTS) {
        if (given.type == type) return &given;
    }
    return nullptr;
}

float dropBase(const ResourceManager& resources, const AssetDrag& drag) {
    return drag.type == AssetType::Mesh ? ViewPlacement::meshBase(resources, MeshHandle{drag.key}) : 0.0f;
}

} // namespace

bool assignsTo(AssetType type, const Scene& scene, EntityId entity) {
    const Assignment* given = assignmentOf(type);
    return given && given->target(scene, entity);
}

void assignAsset(EditorCoreContext& ec, EntityId entity, AssetType type, StorageIndex key) {
    if (const Assignment* given = assignmentOf(type)) given->assign(ec, entity, key);
}

void acceptViewportDrop(EditorContext& ec) {
    const ImVec2 min = ec.viewportPos;
    const ImRect rect(min, ImVec2(min.x + ec.viewportSize.x, min.y + ec.viewportSize.y));
    if (!ImGui::BeginDragDropTargetCustom(rect, ImGui::GetID("##AssetDrop"))) return;

    // Looked at first, so that a drag that could do nothing here is not accepted.
    const FrameContext& ctx = ec.frame;
    const Scene& scene = ec.world();
    const std::optional<std::string> prefab = peekPrefabDrag();
    if (prefab && ctx.visibility && ctx.visibility->hasCamera) {
        // At the top of the scene, and never inside an instance that it lands on.
        const CameraData& camera = ctx.visibility->camera;
        const Math::Ray   ray    = viewportRay(
            camera.invView,
            camera.invProjection,
            ImGui::GetMousePos(),
            min,
            ec.viewportSize
        );
        if (ImGui::AcceptDragDropPayload(PREFAB_DRAG)) {
            const float     focus = ec.state.shell.viewAim.focus;
            const glm::vec3 at    = ViewPlacement::placeAlong(scene, ctx.resources, ray, focus, 0.0f);
            placePrefab(ec, *prefab, at);
        }
    }
    const std::optional<AssetDrag> peeked = peekAssetDrag();
    if (peeked && ctx.visibility && ctx.visibility->hasCamera) {
        const AssetDrag drag = *peeked;
        const CameraData& camera = ctx.visibility->camera;
        const Math::Ray   ray    = viewportRay(
            camera.invView,
            camera.invProjection,
            ImGui::GetMousePos(),
            min,
            ec.viewportSize
        );

        const auto     surface = ViewPlacement::firstSurface(scene, ctx.resources, ray);
        const EntityId hit     = surface ? surface->entity : EntityId{};
        // The entity that takes the asset may be above the one that is hit. A mesh that is dropped on another becomes a new entity and does not replace it.
        EntityId target{};
        if (hit && drag.type != AssetType::Mesh) {
            HierarchyOperations::forSelfAndAncestors(scene, hit, [&](EntityId at) {
                if (assignsTo(drag.type, scene, at)) target = at;
                return !target;
            });
        }
        if (target) {
            if (ImGui::AcceptDragDropPayload(ASSET_DRAG)) {
                assignAsset(ec, target, drag.type, drag.key);
                ec.state.document.selection.select(target);
            }
        } else if (EditorActions::makesEntity(drag.type) && ImGui::AcceptDragDropPayload(ASSET_DRAG)) {
            const float base   = dropBase(ctx.resources, drag);
            const float focus  = ec.state.shell.viewAim.focus;
            const glm::vec3 at = ViewPlacement::placeAlong(scene, ctx.resources, ray, focus, base);
            EditorActions::createFromAsset(ec, drag.type, drag.key, at);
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
    const Scene& scene = ec.world();
    ResourceManager& resources = ec.frame.resources;
    const ViewAim& aim = ec.state.shell.viewAim;
    if (const std::optional<std::string> prefab = peekPrefabDrag()) {
        if (!ImGui::AcceptDragDropPayload(PREFAB_DRAG)) return;
        placePrefab(ec, *prefab, ViewPlacement::placeInView(scene, resources, aim, 0.0f));
        return;
    }
    // Looked at first, so that a drag that makes no entity is not accepted.
    const std::optional<AssetDrag> drag = peekAssetDrag();
    if (!drag || !EditorActions::makesEntity(drag->type) || !ImGui::AcceptDragDropPayload(ASSET_DRAG)) return;
    const glm::vec3 at = ViewPlacement::placeInView(scene, resources, aim, dropBase(resources, *drag));
    EditorActions::createFromAsset(ec, drag->type, drag->key, at);
}

} // namespace Vkm::Engine::EditorActions

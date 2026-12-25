#include "view/view_framing.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "base/math/rotation.h"
#include "core/frame_context.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "view/camera_controller_system.h"
#include "view/editor_viewpoint.h"
#include "resource/resource_manager.h"
#include "core/frame/visibility.h"

namespace Vkm::Engine::ViewFraming {

namespace {

void frame(const FrameContext& ctx, const Math::AABB& box, CameraControllerSystem& camera) {
    const glm::vec3 center = box.center();
    const float radius     = glm::length(box.max - box.min) * 0.5f;
    camera.focusOn(center, fitDistance(radius, camera.fieldOfView()), clearance(ctx, center));
}

} // namespace

float fitDistance(float radius, float fieldOfView) {
    return radius * EditorViewpoint::FRAME_MARGIN / std::sin(fieldOfView * 0.5f);
}

Math::AABB worldBox(const Scene& scene, const ResourceManager& resources, EntityId id) {
    const Transform& local = scene.get<Transform>(id);
    if (const Terrain* terrain = scene.tryGet<Terrain>(id)) {
        const TerrainAsset* asset = resources.tryGet(terrain->terrain);
        if (asset && !asset->heights.empty()) {
            const auto [low, high] = std::minmax_element(asset->heights.begin(), asset->heights.end());
            const float half = asset->size * 0.5f;
            const Math::AABB grid{glm::vec3(-half, *low, -half), glm::vec3(half, *high, half)};
            return Math::transform(terrainModel(scene, id, local), grid);
        }
    }
    // Worked out from the hierarchy, so that a child under a scaled parent has the size it is drawn at.
    const glm::mat4 world = HierarchyOperations::computeWorldMatrix(scene, id);
    const Mesh* mesh = scene.tryGet<Mesh>(id);
    const MeshAsset* asset = mesh ? resources.tryGet(mesh->mesh) : nullptr;
    if (asset && asset->bounds.valid()) return Math::transform(world, asset->bounds);
    const glm::vec3 at(world[3]);
    return {at, at};
}

Math::AABB subtreeBox(const Scene& scene, const ResourceManager& resources, EntityId entity) {
    Math::AABB box = Math::AABB::empty();
    for (const EntityId id : HierarchyOperations::collectSubtree(scene, entity)) {
        if (scene.has<Transform>(id)) box.expand(worldBox(scene, resources, id));
    }
    return box;
}

void viewFromEntity(const Scene& scene, EntityId entity, CameraControllerSystem& camera) {
    if (!camera.isActive() || !scene.has<Transform>(entity)) return;
    const glm::mat4 world = HierarchyOperations::computeWorldMatrix(scene, entity);
    EditorViewpoint view  = camera.viewpoint();
    view.position = glm::vec3(world[3]);
    Math::toYawPitch(Math::computeForward(Math::worldRotationOf(world)), view.yaw, view.pitch);
    camera.lookThrough({});
    camera.setViewpoint(view);
}


void frameSelected(
    const FrameContext& ctx,
    const std::vector<EntityId>& selection,
    CameraControllerSystem& camera
) {
    const Scene& scene = ctx.scene;

    // Each entity once, even when one selected entity is under another.
    std::vector<EntityId> framed;
    std::vector<bool>     counted;
    for (const EntityId selected : selection) {
        if (!scene.isAlive(selected)) continue;
        for (const EntityId id : HierarchyOperations::collectSubtree(scene, selected)) {
            if (!scene.has<Transform>(id)) continue;
            if (counted.size() <= id.slot()) counted.resize(id.slot() + 1, false);
            if (counted[id.slot()]) continue;
            counted[id.slot()] = true;
            framed.push_back(id);
        }
    }
    if (framed.empty()) return;

    // The boxes of the frame follow the poses. An entity that the frame has no box for then adds its own.
    Math::AABB box = Math::AABB::empty();
    std::vector<bool> drawn(counted.size(), false);
    if (ctx.visibility) {
        const Visibility& visibility = *ctx.visibility;
        for (size_t object = 0; object < visibility.entities.size(); ++object) {
            const EntityId id = visibility.entities[object];
            if (id.slot() >= counted.size() || !counted[id.slot()] || !scene.isAlive(id)) continue;
            box.expand(visibility.objects.bounds[object]);
            drawn[id.slot()] = true;
        }
    }
    for (const EntityId id : framed) {
        if (!drawn[id.slot()]) box.expand(worldBox(scene, ctx.resources, id));
    }

    frame(ctx, box, camera);
}

void frameAll(const FrameContext& ctx, CameraControllerSystem& camera) {
    if (!ctx.visibility || ctx.visibility->objects.scene.empty()) return;

    Math::AABB all = Math::AABB::empty();
    const RenderObjects& objects = ctx.visibility->objects;
    for (const uint32_t object : objects.scene) all.expand(objects.bounds[object]);

    frame(ctx, all, camera);
}

float clearance(const FrameContext& ctx, const glm::vec3& target) {
    if (!ctx.visibility) return 0.0f;

    const RenderObjects& objects = ctx.visibility->objects;
    float reach = 0.0f;
    for (const uint32_t object : objects.scene) {
        const Math::AABB& box = objects.bounds[object];
        // On each axis, the farthest corner is at the side of the box that is farther from the target.
        const glm::vec3 corner = glm::max(glm::abs(box.min - target), glm::abs(box.max - target));
        reach = std::max(reach, glm::length(corner));
    }
    return reach;
}

} // namespace Vkm::Engine::ViewFraming

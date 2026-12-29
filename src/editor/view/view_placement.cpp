#include "view/view_placement.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

#include "base/math/axes.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/light/light.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "view/editor_viewpoint.h"
#include "view/view_framing.h"
#include "view/mesh_pick.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/terrain/terrain_brush.h"

namespace Vkm::Engine::ViewPlacement {

namespace {

glm::vec3 faceNormal(const Math::AABB& box, const glm::vec3& onBox) {
    glm::vec3 normal = Math::WORLD_UP;
    float nearest    = std::numeric_limits<float>::infinity();
    for (int axis = 0; axis < 3; ++axis) {
        const float toMin = std::abs(onBox[axis] - box.min[axis]);
        const float toMax = std::abs(onBox[axis] - box.max[axis]);
        if (std::min(toMin, toMax) >= nearest) continue;
        nearest      = std::min(toMin, toMax);
        normal       = glm::vec3(0.0f);
        normal[axis] = toMin < toMax ? -1.0f : 1.0f;
    }
    return normal;
}

glm::vec3 slopeAt(const TerrainAsset& terrain, const glm::vec3& local) {
    const float step   = terrain.spacing();
    const float alongX = terrain.heightAt(local.x + step, local.z) - terrain.heightAt(local.x - step, local.z);
    const float alongZ = terrain.heightAt(local.x, local.z + step) - terrain.heightAt(local.x, local.z - step);
    return glm::normalize(glm::vec3(-alongX, 2.0f * step, -alongZ));
}

} // namespace

std::optional<SurfaceHit> firstSurface(
    const Scene& scene,
    const ResourceManager& resources,
    const Math::Ray& ray,
    const std::vector<EntityId>& ignore,
    Faces faces
) {
    SurfaceHit first{std::numeric_limits<float>::infinity()};
    const auto ignored = [&](EntityId id) {
        return isHidden(scene, id) || std::find(ignore.begin(), ignore.end(), id) != ignore.end();
    };

    scene.forEach<Mesh, Transform>([&](EntityId id, const Mesh& mesh, const Transform&) {
        const MeshAsset* asset = resources.tryGet(mesh.mesh);
        if (!asset || ignored(id)) return;

        // Worked out here, because Drop to Ground may have just moved the entity.
        const glm::mat4 model = HierarchyOperations::computeWorldMatrix(scene, id);
        const Math::AABB box  = Math::transform(model, asset->bounds);
        MeshHit hit;
        if (!Math::rayIntersectsAABB(ray.origin, 1.0f / ray.direction, box, hit.t)) return;
        hit.normal = faceNormal(box, ray.origin + ray.direction * hit.t);
        if (rayHitsDrawnMesh(ray, model, *asset, hit, faces) && hit.t < first.t) first = {hit.t, hit.normal, id};
    });

    scene.forEach<Terrain, Transform>([&](EntityId id, const Terrain& terrain, const Transform& local) {
        const TerrainAsset* asset = resources.tryGet(terrain.terrain);
        if (!asset || ignored(id)) return;

        // A terrain is placed without scale, so a distance in its own space is the same in the world.
        const glm::mat4 model   = terrainModel(scene, id, local);
        const glm::mat4 toLocal = glm::inverse(model);
        const glm::vec3 origin = glm::vec3(toLocal * glm::vec4(ray.origin, 1.0f));
        const glm::vec3 dir    = glm::normalize(glm::mat3(toLocal) * ray.direction);
        float hit = 0.0f;
        if (TerrainBrush::hit(*asset, origin, dir, first.t, hit) && hit < first.t) {
            first = {hit, glm::mat3(model) * slopeAt(*asset, origin + dir * hit), id};
        }
    });

    if (!first.entity) return std::nullopt;
    if (glm::dot(first.normal, ray.direction) > 0.0f) first.normal = -first.normal;
    return first;
}

std::optional<float> dropBelow(const Scene& scene, const ResourceManager& resources, EntityId entity) {
    const std::vector<EntityId> own = HierarchyOperations::collectSubtree(scene, entity);
    const Math::AABB box = ViewFraming::subtreeBox(scene, resources, entity);

    // From the top of the boxes, to find also a surface that the entity has partly sunk into.
    const float lift = box.max.y - box.min.y;
    const glm::vec3 base(box.center().x, box.min.y, box.center().z);
    const Math::Ray down{base + Math::WORLD_UP * lift, -Math::WORLD_UP};
    // The underside of what stands on the entity is no ground.
    if (const std::optional<SurfaceHit> hit = firstSurface(scene, resources, down, own, Faces::Front)) return hit->t - lift;
    if (base.y < 0.0f) return std::nullopt;
    return base.y;
}

namespace {

struct Met {
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f};
};

std::optional<Met> meetWorld(
    const Scene& scene,
    const ResourceManager& resources,
    const ViewAim& aim,
    const std::vector<EntityId>& ignore
) {
    const Math::Ray& ray = aim.ray;
    if (const std::optional<SurfaceHit> hit = firstSurface(scene, resources, ray, ignore)) {
        return Met{ray.origin + ray.direction * hit->t, hit->normal};
    }
    // The ground plane, where the grid is.
    const bool downward = ray.direction.y < 0.0f;
    const std::optional<glm::vec3> ground = downward ? Math::rayHitsLevel(ray, 0.0f) : std::nullopt;
    const float reach = aim.focus * EditorViewpoint::FRAMED_FARTHEST;
    if (ground && glm::distance(ray.origin, *ground) <= reach) return Met{*ground, Math::WORLD_UP};
    return std::nullopt;
}

bool isFloor(const glm::vec3& normal) {
    return normal.y >= glm::length(glm::vec2(normal.x, normal.z));
}

void stepOut(Scene& scene, const ResourceManager& resources, EntityId entity, const Met& wall) {
    glm::vec3& position = scene.get<Transform>(entity).position;
    Math::AABB box = ViewFraming::subtreeBox(scene, resources, entity);
    if (const Light* lamp = scene.tryGet<Light>(entity)) {
        const glm::vec3 bulb(lamp->sourceRadius);
        box.expand({position - bulb, position + bulb});
    }
    const float depth = glm::dot(glm::abs(wall.normal), box.halfExtent())
        - glm::dot(wall.normal, box.center() - wall.point);
    position += wall.normal * std::max(depth, 0.0f);

    // Under a ceiling the entity hangs.
    if (isFloor(-wall.normal)) return;
    const std::optional<float> drop = dropBelow(scene, resources, entity);
    if (drop && *drop <= box.max.y - box.min.y) position.y -= *drop;
}

// How far the entity's mesh reaches below its origin, as the entity is turned and scaled.
float meshBase(const Scene& scene, const ResourceManager& resources, EntityId entity) {
    const Mesh* mesh = scene.tryGet<Mesh>(entity);
    const MeshAsset* asset = mesh ? resources.tryGet(mesh->mesh) : nullptr;
    if (!asset) return 0.0f;
    const glm::mat4 model = HierarchyOperations::computeWorldMatrix(scene, entity);
    return model[3].y - Math::transform(model, asset->bounds).min.y;
}

} // namespace

bool place(Scene& scene, const ResourceManager& resources, EntityId entity, const ViewAim& aim) {
    glm::vec3& position = scene.get<Transform>(entity).position;
    position = glm::vec3(0.0f);
    if (!aim.known) return false;

    const std::vector<EntityId> own = HierarchyOperations::collectSubtree(scene, entity);
    const std::optional<Met> met    = meetWorld(scene, resources, aim, own);
    if (!met) {
        position = aim.ray.origin + aim.ray.direction * aim.focus;
        return false;
    }
    position = met->point + Math::WORLD_UP * meshBase(scene, resources, entity);
    if (!isFloor(met->normal)) stepOut(scene, resources, entity, *met);
    return true;
}

} // namespace Vkm::Engine::ViewPlacement

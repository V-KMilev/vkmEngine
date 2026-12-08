#include "view/view_placement.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <vector>

#include "base/math/axes.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "view/editor_viewpoint.h"
#include "view/view_framing.h"
#include "view/mesh_pick.h"
#include "resource/resource_manager.h"
#include "system/terrain/terrain_brush.h"

namespace Vkm::Engine::ViewPlacement {

std::optional<SurfaceHit> firstSurface(
    const Scene& scene,
    const ResourceManager& resources,
    const Math::Ray& ray,
    const std::vector<EntityId>& ignore
) {
    float nearest = std::numeric_limits<float>::infinity();
    EntityId first{};
    const auto ignored = [&](EntityId id) {
        return isHidden(scene, id) || std::find(ignore.begin(), ignore.end(), id) != ignore.end();
    };

    scene.forEach<Mesh, Transform>([&](EntityId id, const Mesh& mesh, const Transform&) {
        const MeshAsset* asset = resources.tryGet(mesh.mesh);
        if (!asset || ignored(id)) return;

        // The distance is the same in both spaces. The matrix is worked out here, because Drop to Ground may have just moved the entity.
        const glm::mat4 model   = HierarchyOperations::computeWorldMatrix(scene, id);
        const glm::mat4 toLocal = glm::inverse(model);
        const glm::vec3 origin = glm::vec3(toLocal * glm::vec4(ray.origin, 1.0f));
        const glm::vec3 dir    = glm::vec3(toLocal * glm::vec4(ray.direction, 0.0f));
        float hit = 0.0f;
        if (!Math::rayIntersectsAABB(origin, 1.0f / dir, asset->bounds, hit)) return;
        if (!rayHitsDrawnMesh(ray, model, *asset, hit)) return;
        if (hit < nearest) {
            nearest = hit;
            first   = id;
        }
    });

    scene.forEach<Terrain, Transform>([&](EntityId id, const Terrain& terrain, const Transform& local) {
        const TerrainAsset* asset = resources.tryGet(terrain.terrain);
        if (!asset || ignored(id)) return;

        // A terrain is placed without scale, so a distance in its own space is the same in the world.
        const glm::mat4 toLocal = glm::inverse(terrainModel(scene, id, local));
        const glm::vec3 origin = glm::vec3(toLocal * glm::vec4(ray.origin, 1.0f));
        const glm::vec3 dir    = glm::normalize(glm::mat3(toLocal) * ray.direction);
        float hit = 0.0f;
        if (TerrainBrush::hit(*asset, origin, dir, nearest, hit) && hit < nearest) {
            nearest = hit;
            first   = id;
        }
    });

    if (!first) return std::nullopt;
    return SurfaceHit{nearest, first};
}

std::optional<float> dropBelow(const Scene& scene, const ResourceManager& resources, EntityId entity) {
    const std::vector<EntityId> own = HierarchyOperations::collectSubtree(scene, entity);
    const Math::AABB box = ViewFraming::subtreeBox(scene, resources, entity);

    // From the top of the boxes, to find also a surface that the entity has partly sunk into.
    const float lift = box.max.y - box.min.y;
    const glm::vec3 base(box.center().x, box.min.y, box.center().z);
    const Math::Ray down{base + Math::WORLD_UP * lift, -Math::WORLD_UP};
    if (const std::optional<SurfaceHit> hit = firstSurface(scene, resources, down, own)) return hit->t - lift;
    if (base.y < 0.0f) return std::nullopt;
    return base.y;
}

float meshBase(const ResourceManager& resources, MeshHandle mesh) {
    const MeshAsset* asset = resources.tryGet(mesh);
    return asset ? -asset->bounds.min.y : 0.0f;
}

glm::vec3 placeInView(const Scene& scene, const ResourceManager& resources, const ViewAim& aim, float base) {
    if (!aim.known) return glm::vec3(0.0f);
    return placeAlong(scene, resources, aim.ray, aim.focus, base);
}

glm::vec3 placeAlong(
    const Scene& scene,
    const ResourceManager& resources,
    const Math::Ray& ray,
    float focus,
    float base
) {
    const glm::vec3 lift = Math::WORLD_UP * base;
    if (const std::optional<SurfaceHit> hit = firstSurface(scene, resources, ray)) {
        return ray.origin + ray.direction * hit->t + lift;
    }
    // The ground plane, where the grid is.
    const bool downward = ray.direction.y < 0.0f;
    const std::optional<glm::vec3> ground = downward ? Math::rayHitsLevel(ray, 0.0f) : std::nullopt;
    const float reach = focus * EditorViewpoint::FRAMED_FARTHEST;
    if (ground && glm::distance(ray.origin, *ground) <= reach) return *ground + lift;
    return ray.origin + ray.direction * focus;
}

} // namespace Vkm::Engine::ViewPlacement

#include "ecs/component/physics/collider.h"

#include <vector>

#include "vkm_log/assert.h"

#include "ecs/scene.h"
#include "ecs/component/landscape/terrain.h"
#include "resource/collision_meshes.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

thread_local std::vector<Physics::Part> t_parts;  ///< One for each thread, because a query may run on any.

// For a part whose asset has none built yet. The part then touches nothing.
const Physics::TriangleMesh NO_TRIANGLES{};
const Physics::HeightGrid   NO_GROUND{};

void gatherParts(const Scene& scene, EntityId entity, const Collider& collider) {
    t_parts.clear();
    for (const ColliderPart& part : collider.parts) t_parts.push_back(physicsPartOf(scene, entity, part));
}

const Physics::TriangleMesh& trianglesOf(const Scene& scene, const ColliderPart& part) {
    const CollisionMeshes* meshes = scene.findState<CollisionMeshes>();
    const Physics::TriangleMesh* built = meshes ? meshes->find(part.mesh, part.meshScale) : nullptr;
    return built ? *built : NO_TRIANGLES;
}

const Physics::HeightGrid& groundOf(const Scene& scene, EntityId entity) {
    const CollisionMeshes* meshes = scene.findState<CollisionMeshes>();
    const Terrain* terrain = scene.tryGet<Terrain>(entity);
    const Physics::HeightGrid* built = meshes && terrain ? meshes->find(terrain->terrain) : nullptr;
    return built ? *built : NO_GROUND;
}

} // namespace

Physics::Part physicsPartOf(const Scene& scene, EntityId entity, const ColliderPart& part) {
    Physics::Part out;
    out.center      = part.shape == ColliderShape::Terrain ? glm::vec3(0.0f) : part.center;
    out.halfExtents = part.halfExtents;
    out.radius      = part.radius;
    out.halfHeight  = part.halfHeight;
    switch (part.shape) {
        case ColliderShape::Box:
            out.shape = Physics::Shape::Box;
            break;
        case ColliderShape::Capsule:
            out.shape = Physics::Shape::Capsule;
            break;
        case ColliderShape::Mesh:
            out.shape = Physics::Shape::Triangles;
            out.mesh  = &trianglesOf(scene, part);
            break;
        case ColliderShape::Terrain:
            out.shape = Physics::Shape::HeightGrid;
            out.grid  = &groundOf(scene, entity);
            break;
        case ColliderShape::Count:
            VKM_ASSERT(false, "Count is no shape");
            break;
    }
    return out;
}

bool colliderPartBuilt(const Scene& scene, const ColliderPart& part) {
    const CollisionMeshes* meshes = scene.findState<CollisionMeshes>();
    return part.shape != ColliderShape::Mesh || !meshes || !meshes->isBuilding(part.mesh, part.meshScale);
}

void buildColliderTriangles(Scene& scene, const ResourceManager& resources) {
    CollisionMeshes& meshes = scene.state<CollisionMeshes>();
    scene.forEach<Collider>([&](EntityId id, const Collider& collider) {
        for (const ColliderPart& part : collider.parts) {
            if (part.shape == ColliderShape::Mesh) meshes.request(resources, part.mesh, part.meshScale);
            if (part.shape != ColliderShape::Terrain) continue;
            if (const Terrain* terrain = scene.tryGet<Terrain>(id)) meshes.request(resources, terrain->terrain);
        }
    });
    // After the requests: one of a mesh that changed starts no build where one has just ended, so a tick may run between two.
    meshes.collectBuilds();
    meshes.dropUnrequested();
}

Physics::AABB colliderLocalBounds(const Scene& scene, EntityId entity, const Collider& collider) {
    gatherParts(scene, entity, collider);
    return Physics::bodyBounds(t_parts.data(), static_cast<uint32_t>(t_parts.size()));
}

} // namespace Vkm::Engine

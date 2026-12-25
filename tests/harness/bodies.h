#pragma once

// The bodies and the ground of a test's world.

#include <string>
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/component/landscape/terrain.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Test {

inline Engine::ColliderPart box(const glm::vec3& halfExtents, const glm::vec3& center = glm::vec3(0.0f)) {
    Engine::ColliderPart part;
    part.shape       = Engine::ColliderShape::Box;
    part.halfExtents = halfExtents;
    part.center      = center;
    return part;
}

/**
 * @brief A capsule along +Y.
 *
 * With a half height of 0 it is a sphere.
 */
inline Engine::ColliderPart capsule(float radius, float halfHeight) {
    Engine::ColliderPart part;
    part.shape      = Engine::ColliderShape::Capsule;
    part.radius     = radius;
    part.halfHeight = halfHeight;
    return part;
}

/**
 * @brief Add a body with one collider part.
 *
 * @param scene    The scene it goes into.
 * @param position Where it stands.
 * @param part     Its only part.
 * @param motion   How the solver moves it.
 * @param rotation How it is turned.
 * @return The entity.
 */
inline Engine::EntityId addBody(
    Engine::Scene& scene,
    const glm::vec3& position,
    const Engine::ColliderPart& part,
    Physics::Motion motion = Physics::Motion::Dynamic,
    const glm::quat& rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)
) {
    const Engine::EntityId id = scene.createEntity();
    Engine::Transform transform;
    transform.position = position;
    transform.rotation = rotation;
    scene.add(id, transform);
    Engine::Rigidbody body;
    body.motion = motion;
    scene.add(id, body);
    Engine::Collider collider;
    collider.parts = {part};
    scene.add(id, collider);
    return id;
}

/// Add a static slab 40 m across with its top at @p top.
inline Engine::EntityId addFloor(Engine::Scene& scene, float top = 0.0f) {
    return addBody(scene, {0.0f, top - 0.5f, 0.0f}, box({20.0f, 0.5f, 20.0f}), Physics::Motion::Static);
}

/// Add a dynamic unit cube centered at @p position.
inline Engine::EntityId addCrate(Engine::Scene& scene, const glm::vec3& position) {
    return addBody(scene, position, box(glm::vec3(0.5f)));
}

/**
 * @brief Add a static terrain 32 m across, flat at @p height above its entity.
 *
 * @param scene     The scene it goes into.
 * @param resources Gets the terrain asset.
 * @param height    The height of every vertex, in local meters.
 * @param at        Where the entity stands, and how it is turned.
 * @param name      The name of the asset.
 * @return The entity.
 */
inline Engine::EntityId addTerrain(
    Engine::Scene& scene,
    Engine::ResourceManager& resources,
    float height,
    const Engine::Transform& at = {},
    const std::string& name = "test:ground"
) {
    Engine::TerrainAsset terrain;
    terrain.resolution = 33;
    terrain.size       = 32.0f;
    terrain.heights.assign(terrain.vertexCount(), height);
    terrain.weights.assign(terrain.vertexCount() * Engine::TerrainAsset::WEIGHTS_PER_VERTEX, 0);

    Engine::ColliderPart ground;
    ground.shape = Engine::ColliderShape::Terrain;
    const Engine::EntityId id = addBody(scene, at.position, ground, Physics::Motion::Static, at.rotation);
    scene.add(id, Engine::Terrain{resources.add(std::move(terrain), name)});
    return id;
}

inline glm::vec3 positionOf(Engine::Scene& scene, Engine::EntityId id) {
    return scene.get<Engine::Transform>(id).position;
}

inline Engine::Rigidbody& bodyOf(Engine::Scene& scene, Engine::EntityId id) {
    return scene.get<Engine::Rigidbody>(id);
}

} // namespace Vkm::Test

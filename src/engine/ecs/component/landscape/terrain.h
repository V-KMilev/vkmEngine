#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/component/audio/ground_sound.h"
#include "ecs/entity.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;
struct Transform;

/**
 * @brief Puts a terrain asset in the world, centered on the entity.
 *
 * The entity's scale is ignored.
 */
struct Terrain {
    AssetRef<TerrainAsset>   terrain;
    bool                     castShadows = true;
    std::vector<GroundSound> groundSounds{};
};

/**
 * @brief The model matrix of a terrain: the world position and rotation of its entity, without the scale.
 *
 * @param scene  The scene that holds the entity.
 * @param entity The terrain's entity.
 * @param local  The entity's Transform, relative to its parent.
 * @return The model matrix.
 */
glm::mat4 terrainModel(const Scene& scene, EntityId entity, const Transform& local);

/**
 * @brief The layer painted strongest at a point of the world on a terrain (TerrainAsset::strongestLayerAt): what the ground is where a character's feet are on its CharacterController::groundEntity.
 *
 * @param scene     The scene that holds the entity.
 * @param resources Holds the terrain's asset.
 * @param entity    The terrain's entity, or any other.
 * @param point     In world space. Only where it lies across the ground counts.
 * @return The layer's index, or none when the entity has no Terrain, or its asset is not loaded or has a fault.
 */
std::optional<uint32_t> terrainLayerAt(
    const Scene& scene,
    const ResourceManager& resources,
    EntityId entity,
    const glm::vec3& point
);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Terrain)
    VKM_F(terrain)
    VKM_F(castShadows, "Whether its ground casts shadows, and its plants where their layer does")
    VKM_F(groundSounds, "What each painted layer sounds like underfoot, in the layers' order")
VKM_REFLECT_END()

#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

class Scene;
struct Transform;

/**
 * @brief Puts a terrain asset in the world, centered on the entity. The entity's scale is ignored.
 */
struct Terrain {
    AssetRef<TerrainAsset> terrain;
    bool                   castShadows = true;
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

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Terrain)
    VKM_F(terrain)
    VKM_F(castShadows, "Whether its ground casts shadows, and its plants where their layer does")
VKM_REFLECT_END()

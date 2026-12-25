#include "ecs/component/landscape/terrain.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/scene.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

glm::mat4 terrainModel(const Scene& scene, EntityId entity, const Transform& local) {
    return glm::translate(glm::mat4(1.0f), resolvedWorldPosition(scene, entity, local))
        * glm::mat4_cast(resolvedWorldRotation(scene, entity, local));
}

std::optional<uint32_t> terrainLayerAt(
    const Scene& scene,
    const ResourceManager& resources,
    EntityId entity,
    const glm::vec3& point
) {
    const Terrain* terrain    = scene.tryGet<Terrain>(entity);
    const Transform* local    = scene.tryGet<Transform>(entity);
    const TerrainAsset* asset = terrain ? resources.tryGet(terrain->terrain) : nullptr;
    if (!asset || !local) return std::nullopt;
    const glm::vec4 at = glm::inverse(terrainModel(scene, entity, *local)) * glm::vec4(point, 1.0f);
    return asset->strongestLayerAt(at.x, at.z);
}

} // namespace Vkm::Engine

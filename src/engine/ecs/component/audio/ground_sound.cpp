#include "ecs/component/audio/ground_sound.h"

#include <cstdint>
#include <optional>

#include "ecs/component/landscape/terrain.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

const GroundSound* groundSoundAt(
    const Scene& scene,
    const ResourceManager& resources,
    EntityId ground,
    const glm::vec3& point
) {
    const Terrain* terrain = scene.tryGet<Terrain>(ground);
    if (terrain && !terrain->groundSounds.empty()) {
        const std::optional<uint32_t> layer = terrainLayerAt(scene, resources, ground, point);
        if (layer && *layer < terrain->groundSounds.size()) return &terrain->groundSounds[*layer];
    }
    return scene.tryGet<GroundSound>(HierarchyOperations::findInSelfOrAncestors<GroundSound>(scene, ground));
}

} // namespace Vkm::Engine

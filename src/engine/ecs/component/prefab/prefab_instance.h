#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ecs/held_json.h"

namespace Vkm::Engine {

/**
 * @brief One field of an instance that has another value than its prefab.
 */
struct PrefabOverride {
    uint32_t    uid = 0;    ///< PrefabEntity::uid of the entity.
    std::string component;  ///< Its name in the file, e.g. "Light".
    std::string field;      ///< Its name in that component, e.g. "intensity". A behavior's has the type before it, e.g. "Lever.door", or "Lever#2.door" on the entity's second Lever.
    HeldJson    value;
};

/**
 * @brief Marks an entity as the root of a prefab built into the scene.
 *
 * A scene file keeps no entities below it, and a load builds them from the prefab again.
 */
struct PrefabInstance {
    std::string                 source;        ///< The path of the prefab file, e.g. "prefabs/lamp_post.json".
    std::vector<PrefabOverride> overrides;
    uint64_t                    fileHash = 0;  ///< Of the file's bytes when this was last built from it or saved to it, 0 for neither. Not in a scene file.
};

} // namespace Vkm::Engine

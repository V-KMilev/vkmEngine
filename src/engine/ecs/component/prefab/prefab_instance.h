#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Vkm::Engine {

/**
 * @brief One field of an instance that has another value than its prefab.
 */
struct PrefabOverride {
    uint32_t    uid = 0;    ///< PrefabEntity::uid of the entity.
    std::string component;  ///< Its name in the file, e.g. "Light".
    std::string field;      ///< Its name in that component, e.g. "intensity".
    std::string value;      ///< As JSON text.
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

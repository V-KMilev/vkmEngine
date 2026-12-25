#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Vkm::Engine {

/**
 * @brief A hash of a world: its scene file, and the path and the content of each prefab file that it uses.
 *
 * Different line ends give the same hash.
 *
 * The server and the client must load the same world, because the network names an entity by its slot.
 *
 * @param scene   The content of the scene file.
 * @param prefabs As SceneSerializer::prefabsOf gives them.
 * @return The hash. It is never zero.
 */
uint64_t fingerprintWorld(const std::string& scene, const std::vector<std::string>& prefabs);

} // namespace Vkm::Engine

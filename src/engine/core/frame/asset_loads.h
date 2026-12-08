#pragma once

#include <cstddef>
#include <cstdint>

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief How many meshes and textures of @p resources are still decoding: the two kinds that load off the frame.
 *
 * @param resources The graph to count in.
 * @param newest    The newest load counted, as newestLoad() answered.
 * @return 0 once each has landed or failed.
 */
size_t assetsLoading(const ResourceManager& resources, uint64_t newest = UINT64_MAX);

/**
 * @brief The newest load decoding now, so that assetsLoading() can count those and no later one.
 *
 * @param resources The graph to look in.
 * @return Its Resource::uid, which only rises from one asset to the next; 0 when nothing decodes.
 */
uint64_t newestLoad(const ResourceManager& resources);

} // namespace Vkm::Engine

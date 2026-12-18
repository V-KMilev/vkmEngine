#include "core/frame/terrain_frame.h"

#include <cmath>

namespace Vkm::Engine::TerrainChunks {

float levelFrom(uint32_t level, float chunkWidth) {
    return std::ldexp(REACH * chunkWidth, static_cast<int>(level) - 1);
}

uint32_t levelAt(float distance, float chunkWidth) {
    uint32_t level = 0;
    while (level + 1 < LEVELS && distance > levelFrom(level + 1, chunkWidth)) ++level;
    return level;
}

} // namespace Vkm::Engine::TerrainChunks

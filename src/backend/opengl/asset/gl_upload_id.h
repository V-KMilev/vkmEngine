#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief A number no upload of a GPU copy has had before, of whatever kind (uploadId()).
 *
 * Called on the render thread alone.
 *
 * @return The next number, from 1.
 */
uint64_t newUploadId();

} // namespace Vkm::Engine

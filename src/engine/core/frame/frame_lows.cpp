#include "core/frame/frame_lows.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <numeric>

#include "vkm_log/assert.h"

namespace Vkm::Engine {

double meanOfSlowest(float* first, float* last, size_t per) {
    VKM_ASSERT(first < last && per > 0, "a low is of at least one frame, one for each per of them");
    const size_t frames  = static_cast<size_t>(last - first);
    const auto   slowest = static_cast<std::ptrdiff_t>(std::max<size_t>(1, frames / per));
    std::nth_element(first, first + slowest - 1, last, std::greater<>());
    return std::accumulate(first, first + slowest, 0.0) / static_cast<double>(slowest);
}

} // namespace Vkm::Engine

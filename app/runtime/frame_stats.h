#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <numeric>
#include <vector>

#include "core/frame/frame_lows.h"

namespace Vkm::App {

/**
 * @brief How long the frames of a run took, in milliseconds.
 */
struct FrameStats {
    size_t frames    = 0;
    float  averageMs = 0.0f;
    float  medianMs  = 0.0f;
    float  low1Ms    = 0.0f;  ///< The average of the slowest 1% of the frames (Engine::meanOfSlowest).
    float  low01Ms   = 0.0f;  ///< The average of the slowest 0.1%.
    float  worstMs   = 0.0f;
    size_t spikes    = 0;     ///< Frames that took more than twice the median, or twice DISPLAY_FRAME_MS if the median is shorter.
};

constexpr float DISPLAY_FRAME_MS = 1000.0f / 240.0f;  ///< The length of a frame at 240 Hz. The checks below take a shorter one as this long.

/**
 * @brief Compute the statistics of a run.
 *
 * @param ms The time of each frame in milliseconds, in any order.
 * @return All are 0 when there are no frames.
 */
inline FrameStats summarizeFrames(std::vector<float> ms) {
    FrameStats stats;
    if (ms.empty()) return stats;

    // The lows reorder the frames, so they come before the sort.
    float* const first = ms.data();
    float* const last  = first + ms.size();

    stats.low1Ms  = static_cast<float>(Engine::meanOfSlowest(first, last, Engine::LOW1_PER));
    stats.low01Ms = static_cast<float>(Engine::meanOfSlowest(first, last, Engine::LOW01_PER));

    std::sort(ms.begin(), ms.end(), std::greater<>());
    const double sum = std::accumulate(ms.begin(), ms.end(), 0.0);

    stats.frames    = ms.size();
    stats.averageMs = static_cast<float>(sum / static_cast<double>(ms.size()));
    stats.medianMs  = ms[ms.size() / 2];
    stats.worstMs   = ms.front();
    const float spike = 2.0f * std::max(stats.medianMs, DISPLAY_FRAME_MS);
    stats.spikes      = static_cast<size_t>(std::count_if(ms.begin(), ms.end(), [spike](float frame) {
        return frame > spike;
    }));
    return stats;
}

constexpr float STEADY_LOW1_RATIO = 1.5f;  ///< The most that the average of the slowest 1% may be, as a multiple of the average of all frames.

/// Whether a run has no spike and keeps within STEADY_LOW1_RATIO.
inline bool isSteady(const FrameStats& stats) {
    const float steadyLow1Ms = STEADY_LOW1_RATIO * std::max(stats.averageMs, DISPLAY_FRAME_MS);
    return stats.low1Ms <= steadyLow1Ms && stats.spikes == 0;
}

} // namespace Vkm::App

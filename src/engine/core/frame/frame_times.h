#pragma once

#include <optional>

namespace Vkm::Engine {

/**
 * @brief What the last frame's time went to, for a system that measures frames or shows them, as the bench does.
 *
 * Written by one frame, read by the next.
 */
struct FrameTimes {
    double                worked = 0.0;  ///< Seconds the frame thread spent on the last frame before its present, from the clock's start of the frame.
    double                waited = 0.0;  ///< Seconds the frame thread waited in the last present: for the display or the GPU, for the frame cap, behind a loading screen.
    std::optional<double> gpu;           ///< Seconds the GPU took for the newest frame it has answered (RenderBackend::gpuSeconds); none where nothing timed one.
    std::optional<double> latency;       ///< Seconds from the start of the newest frame shown, as its input was read, to when it was shown, with every wait in it (RenderBackend::latency says what comes after); none where nothing tells when a frame is shown.
};

} // namespace Vkm::Engine

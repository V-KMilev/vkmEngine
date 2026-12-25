#pragma once

#include <cstdint>

namespace Vkm::Engine {

namespace Config {

    constexpr uint32_t DEFAULT_TICK_RATE = 64;  ///< Ticks a second.

    /// At fewer ticks a second, a step is longer than MAX_FRAME_ACCUMULATOR, and fixedUpdate would never run.
    constexpr uint32_t MIN_TICK_RATE = 4;
    constexpr uint32_t MAX_TICK_RATE = 480;

    constexpr float MAX_FRAME_ACCUMULATOR = 0.25f;  ///< Most seconds the accumulator holds, so a hitch cannot queue ticks faster than frames run.

    static_assert(
        1.0f / static_cast<float>(MIN_TICK_RATE) <= MAX_FRAME_ACCUMULATOR,
        "A step longer than the accumulator cap can never be consumed, "
        "so the slowest allowed tick rate would never tick at all"
    );

    /**
     * @brief The tick rate that a project gets for the one it asked for.
     *
     * Pace by this value, never by the one asked for.
     *
     * @param ticksPerSecond The rate asked for.
     * @return Clamped to [MIN_TICK_RATE, MAX_TICK_RATE].
     */
    constexpr uint32_t clampTickRate(uint32_t ticksPerSecond) {
        return ticksPerSecond < MIN_TICK_RATE ? MIN_TICK_RATE
            : ticksPerSecond > MAX_TICK_RATE ? MAX_TICK_RATE
            : ticksPerSecond;
    }

} // namespace Config

} // namespace Vkm::Engine

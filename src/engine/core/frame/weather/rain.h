#pragma once

namespace Vkm::Engine {

/**
 * @brief The rain over the scene at one moment, and what it has left on the ground.
 */
struct Rain {
    /// How wet ground is that lies open to the sky, 0 to 1 each.
    struct Ground {
        float wet   = 0.0f;  ///< How far the surface has taken water in.
        float pools = 0.0f;  ///< How far the puddles are filled.

        /// The ground under a rain of strength @p fall that has lasted.
        static Ground under(float fall);

        /**
         * @brief The ground after more of the same weather.
         *
         * @param fall    How hard it rains.
         * @param seconds For how long.
         */
        Ground after(float fall, double seconds) const;
    };

    static constexpr float REACH = 550.0f;  ///< How far off a downpour takes all but a third of a thing away, in meters.

    float  fall = 0.0f;  ///< How hard it rains: 0 not at all, 1 a downpour.
    Ground ground;

    /// Whether it rains or the ground is wet.
    bool shows() const { return fall > 0.0f || ground.wet > 0.0f; }

    /// How much of the sky the clouds take at least, for a rain of strength @p fall to come from them.
    static float gathers(float fall);
};

} // namespace Vkm::Engine

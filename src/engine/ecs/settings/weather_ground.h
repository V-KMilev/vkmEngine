#pragma once

namespace Vkm::Engine {

struct WeatherSettings;

/**
 * @brief What the weather has left on ground that lies open to the sky, and on water, 0 to 1 each but the depth.
 */
struct WeatherGround {
    float wet   = 0.0f;  ///< How far the surface has taken water in.
    float pools = 0.0f;  ///< How far its puddles are filled.
    float snow  = 0.0f;  ///< How far snow covers it.
    float deep  = 0.0f;  ///< How deep that snow lies, in meters.
    float ice   = 0.0f;  ///< How far still water is frozen over (IcedWater).

    /// The ground in weather that has lasted.
    static WeatherGround under(const WeatherSettings& weather);

    /**
     * @brief The ground after more of the same weather.
     *
     * @param weather What falls.
     * @param seconds For how long.
     */
    WeatherGround after(const WeatherSettings& weather, double seconds) const;

    /// Whether nothing is left on the ground.
    bool isBare() const { return wet <= 0.0f && pools <= 0.0f && snow <= 0.0f && deep <= 0.0f; }
};

} // namespace Vkm::Engine

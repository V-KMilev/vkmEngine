#pragma once

#include "core/frame/weather/clouds.h"
#include "core/frame/weather/lightning.h"
#include "core/frame/weather/wind.h"
#include "ecs/settings/weather_ground.h"
#include "ecs/settings/weather_settings.h"

namespace Vkm::Engine {

struct WeatherCourse;

/**
 * @brief The scene's weather at the moment being computed.
 *
 * Held by the scene (Scene::state) and worked out by WeatherSystem once a tick and once a frame; never saved.
 */
struct WeatherData {
    static constexpr float BLOWN_HIGH = 0.6f;  ///< Over how many meters above the ground what the wind tears off it thins to a third.

    /// The share of the light that the weather's air takes over each meter.
    struct Haze {
        float falling = 0.0f;  ///< Rain and snow.
        float fog     = 0.0f;  ///< Where it is thickest.
        float blown   = 0.0f;  ///< What the wind tears off the ground, right over it: loose snow, or the spray of the rain.
        float dust    = 0.0f;  ///< The same in a fog, whose color it has.
        float indoors = 0.0f;  ///< WeatherSettings::fogIndoors.

        bool any() const { return falling > 0.0f || fog > 0.0f || blown > 0.0f; }

        /// How much more of the light a meter of the open air takes than one under a roof.
        float onlyOutdoors() const { return falling + blown + dust + fog * (1.0f - indoors); }
    };

    double          seconds = 0.0;  ///< The moment that this is of, on the world's clock. While a host previews the effects of a still world, it runs on beyond that clock (HostChrome::effectPreview).
    WeatherSettings now;            ///< On its way to what is asked for (Environment::weather), or there.
    Wind            wind;
    Clouds          clouds;
    WeatherGround   ground;
    Lightning       lightning;

    /**
     * @brief The weather that a course has at a moment.
     *
     * @param course  The change that the weather is on.
     * @param seconds On the world's clock. Before the start, a change that takes any time is still at WeatherCourse::from.
     */
    static WeatherData on(const WeatherCourse& course, double seconds);

    /// Whether rain or snow is in the air.
    bool falls() const { return now.rain > 0.0f || now.snow > 0.0f; }

    Haze haze() const;

    /// Whether the picture asks what lies open to the sky: for the rain to fall on, for the air to stay out of, or for a flash to light.
    bool meetsGround() const { return falls() || haze().onlyOutdoors() > 0.0f || !ground.isBare() || lightning.often > 0.0f; }
};

} // namespace Vkm::Engine

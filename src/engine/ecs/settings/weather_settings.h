#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include <glm/glm.hpp>

#include "base/reflect/enum_names.h"
#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief A weather to ask for by its name.
 */
enum class WeatherPreset : uint8_t {
    Clear,  ///< No weather, as a scene has it at first.
    Cloudy,
    Fog,
    Rain,
    Storm,
    Hurricane,
    Snow,
    Blizzard,
    Sandstorm,
    Count  ///< The number of presets; not a preset.
};

/**
 * @brief The weather that is asked for, to which the scene's own glides (WeatherSystem).
 *
 * Its defaults are a clear sky and still air.
 */
struct WeatherSettings {
    static constexpr float DEEPEST_SNOW = 1.0f;  ///< The most of snowDepth, in meters.

    float clouds    = 0.0f;
    float fog       = 0.0f;
    float rain      = 0.0f;
    float snow      = 0.0f;
    float snowDepth = 0.0f;
    float ice       = 0.0f;
    float lightning = 0.0f;

    float     fogHeight  = 0.0f;
    float     fogFalloff = 120.0f;
    float     fogIndoors = 0.0f;
    glm::vec3 fogColor   = glm::vec3(1.0f);

    float windSpeed     = 0.0f;
    float windDirection = 0.0f;
    float gusts         = 0.5f;

    float changeSeconds = 20.0f;

    /**
     * @brief Take the clouds, the fog and its color, the wind, what falls, the snow that lies and the ice from a preset.
     *
     * @param preset Which. The fog's shape, the wind's direction and the seconds of a change stay as they are.
     */
    void set(WeatherPreset preset);

    /// The preset that this is, whatever the color of its fog, or none.
    std::optional<WeatherPreset> preset() const;

    /**
     * @brief Bring each value into its range, and the wind's direction into one turn, so that a game may add to any without end.
     *
     * @return The name of a value that was no number, such as what a division by zero leaves, and is now what it is by default. Empty when each was one.
     */
    std::string_view limit();

    /**
     * @brief The wind's velocity between its gusts.
     *
     * @return World X and Z, in meters a second.
     */
    glm::vec2 windVelocity() const;

    /**
     * @brief The weather on the way from one to another.
     *
     * @param from  The weather at a share of 0.
     * @param to    The weather at a share of 1. The result takes its changeSeconds.
     * @param share How far on the way, 0 to 1.
     * @return Their mix. The wind turns through its velocity, so it dies down between two opposite winds. A fog that comes or goes keeps its shape and color.
     */
    static WeatherSettings mix(const WeatherSettings& from, const WeatherSettings& to, float share);

    bool operator==(const WeatherSettings& other) const;
    bool operator!=(const WeatherSettings& other) const { return !(*this == other); }
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::WeatherPreset, "Clear", "Cloudy", "Fog", "Rain", "Storm", "Hurricane", "Snow", "Blizzard", "Sandstorm")

VKM_REFLECT_BEGIN(::Vkm::Engine::WeatherSettings)
    VKM_F(clouds, 0.0f, 1.0f, "How much of the sky they cover: 0.5 leaves gaps for the sun, 1 none. Over a procedural sky only")
    VKM_F(fog, 0.0f, 1.0f, "How thick it lies: 0.2 a mist, 0.5 hides what is 120 m off, 1 what is 15 m off. A thick one hides the sun. The lights shine through it, and a gale whirls it up over the ground")
    VKM_F(rain, 0.0f, 1.0f, "How hard it rains: 0.1 a drizzle, 0.5 a steady rain, 1 a downpour. It gathers the clouds it needs")
    VKM_F(snow, 0.0f, 1.0f, "How hard it snows: 0.1 a few flakes, 0.5 a steady snowfall, 1 a blizzard. It gathers clouds as rain does, and lies on what is open")
    VKM_F(snowDepth, 0.0f, WeatherSettings::DEEPEST_SNOW, "How deep snow lies on open ground, in meters, whether or not more falls: 0.1 hides the grass, 0.5 buries a bench. It grows and melts over minutes")
    VKM_F(ice, 0.0f, 1.0f, "How far still water is frozen over: 0.7 closes it within minutes, and it carries who walks there, 1 is thick and white. Under 0.5 it stays open in places. The more waves a water takes, the later it freezes, and the open sea never does")
    VKM_F(lightning, 0.0f, 1.0f, "How often it strikes, with its thunder: 0.3 a storm far and wide, 1 a strike every few seconds")
    VKM_F(fogHeight, -1000.0f, 1000.0f, "The world height up to which the fog is thickest")
    VKM_F(fogFalloff, 0.1f, 1000.0f, "Over how many meters above Fog Height it thins to a third: 3 lies low over the ground, 120 stands high over the houses")
    VKM_F(fogIndoors, 0.0f, 1.0f, "How much of the fog lies under a roof too: 0 none, 1 all of it, as for a cave or a hall")
    VKM_F(fogColor, 0.0f, 1.0f, "The tint of the light that the fog scatters: white for water, darker for smoke, brown for dust")
    VKM_F(windSpeed, 0.0f, 60.0f, "Between the gusts, in m/s: 3 stirs leaves, 8 moves branches, 20 is a gale, 33 a hurricane")
    VKM_F(windDirection, -360.0f, 360.0f, "Degrees round from +Z toward +X: the way the wind blows")
    VKM_F(gusts, 0.0f, 1.0f, "How far the wind swells and drops: 0 blows evenly")
    VKM_F(changeSeconds, 0.0f, 600.0f, "How long the weather takes to become this one")
VKM_REFLECT_END()

namespace Vkm::Engine {

inline bool WeatherSettings::operator==(const WeatherSettings& other) const { return Reflect::same(*this, other); }

} // namespace Vkm::Engine

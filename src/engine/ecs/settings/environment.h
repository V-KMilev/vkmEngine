#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/settings/acoustics_settings.h"
#include "ecs/settings/baked_light_settings.h"
#include "ecs/settings/night_sky_settings.h"
#include "ecs/settings/sky_settings.h"
#include "ecs/settings/wave_settings.h"
#include "ecs/settings/weather_chances.h"
#include "ecs/settings/weather_settings.h"

namespace Vkm::Engine {

/**
 * @brief Where the sun or the moon stands, as two angles.
 */
struct SkyAngles {
    float elevation = 0.0f;  ///< Degrees above the horizon, negative below it.
    float azimuth   = 0.0f;  ///< Degrees around the horizon, from +Z toward +X.
};

/**
 * @brief What holds for the whole scene: the sky, the night sky, the weather, how its spaces sound, its waves, and how finely its light is baked.
 */
struct Environment {
    SkySettings        sky;
    NightSkySettings   night;
    WeatherSettings    weather;
    WeatherChances     weatherChances;
    AcousticsSettings  acoustics;
    WaveSettings       waves;
    BakedLightSettings bakedLight;

    /**
     * @brief Where the sun stands.
     *
     * @return The angles in degrees.
     */
    SkyAngles sunAngles() const {
        return {sky.sunElevation, sky.sunAzimuth};
    }

    /**
     * @brief Where the moon stands: opposite the sun, MOON_TILT higher.
     *
     * @return The angles in degrees.
     */
    SkyAngles moonAngles() const {
        return {-sky.sunElevation + NightSkySettings::MOON_TILT, sky.sunAzimuth + 180.0f};
    }

    /**
     * @brief The direction from the world to the sun.
     *
     * @return The direction, with length 1.
     */
    glm::vec3 sunDirection() const {
        const SkyAngles a = sunAngles();
        return directionFromAngles(a.elevation, a.azimuth);
    }

    /**
     * @brief The direction from the world to the moon.
     *
     * @return The direction, with length 1.
     */
    glm::vec3 moonDirection() const {
        const SkyAngles a = moonAngles();
        return directionFromAngles(a.elevation, a.azimuth);
    }

    /**
     * @brief The direction that a pair of angles points in.
     *
     * @param elevationDeg Degrees above the horizon.
     * @param azimuthDeg   Degrees around the horizon, from +Z toward +X.
     * @return The direction, with length 1.
     */
    static glm::vec3 directionFromAngles(float elevationDeg, float azimuthDeg);
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Environment)
    VKM_F(sky)
    VKM_F(night)
    VKM_F(weather, "A weather to start from: it sets the clouds, the fog, the wind and what falls")
    VKM_F(weatherChances)
    VKM_F(acoustics)
    VKM_F(waves)
    VKM_F(bakedLight)
VKM_REFLECT_END()

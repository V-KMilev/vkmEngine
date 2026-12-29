#pragma once

#include <glm/glm.hpp>

namespace Vkm::Engine {

struct SkySettings;

} // namespace Vkm::Engine

/**
 * @brief The atmosphere of the procedural sky: a planet like the Earth, with Rayleigh, Mie and ozone layers, in meters.
 *
 * The backend writes these values into the start of every shader.
 */
namespace Vkm::Engine::Atmosphere {

constexpr float PLANET_RADIUS = 6371000.0f;  ///< At sea level.
constexpr float TOP_RADIUS    = 6471000.0f;  ///< Where the atmosphere ends.
constexpr float EYE_ALTITUDE  = 1000.0f;     ///< How high above sea level the scene is.

inline const glm::vec3 RAYLEIGH_SCATTERING = {5.802e-6f, 13.558e-6f, 33.1e-6f};  ///< At sea level, per meter (Bruneton's values). Rayleigh absorbs nothing.
constexpr float RAYLEIGH_SCALE_HEIGHT = 8000.0f;

constexpr float MIE_SCATTERING   = 21.0e-6f;  ///< At sea level, per meter, the same for every color.
constexpr float MIE_EXTINCTION   = 1.1f;      ///< The ratio of extinction to scattering.
constexpr float MIE_SCALE_HEIGHT = 1200.0f;

inline const glm::vec3 OZONE_ABSORPTION = {0.650e-6f, 1.881e-6f, 0.085e-6f};  ///< Per meter where the layer is densest (Hillaire's values). Ozone scatters nothing.
constexpr float OZONE_ALTITUDE   = 25000.0f;  ///< Where the ozone is densest.
constexpr float OZONE_HALF_WIDTH = 15000.0f;  ///< How far above and below that altitude the density falls to zero, in a straight line.

constexpr float GROUND_ALBEDO = 0.3f;  ///< The share of light that the planet's ground reflects.

constexpr int TRANSMITTANCE_STEPS = 256;  ///< How many samples are taken along a path to the top of the atmosphere. The GPU's table uses the same number, so the sun's color and the sky's agree.

constexpr float MIE_G = 0.76f;  ///< The asymmetry of the Mie phase function. A higher value keeps the haze closer around the sun.

/**
 * @brief The coefficients of the air for one sky, per meter at sea level.
 *
 * Mie's are multiplied by `SkySettings::mie`.
 */
struct Coefficients {
    glm::vec3 rayleighScattering;  ///< Also the extinction.
    glm::vec3 mieScattering;
    glm::vec3 mieExtinction;       ///< Scattering plus absorption.

    bool operator==(const Coefficients& other) const {
        return rayleighScattering == other.rayleighScattering
            && mieScattering      == other.mieScattering
            && mieExtinction      == other.mieExtinction;
    }
};

/**
 * @brief The coefficients of the air for @p sky.
 *
 * @param sky Gives the haze scale.
 * @return The Rayleigh and Mie coefficients.
 */
Coefficients coefficients(const SkySettings& sky);

/**
 * @brief The share of sunlight that gets through @p air, compared with a sun straight over the eye.
 *
 * @param air       Ozone is always added.
 * @param sunHeight The sine of the sun's elevation.
 * @param altitude  How high above sea level the light arrives. A higher place lies above more of the haze, and the sun sets there later.
 * @return For each color channel, 1 at the zenith and 0 when the planet hides the sun. Over the eye's altitude, a little more than 1 at the zenith.
 */
glm::vec3 sunTransmittance(const Coefficients& air, float sunHeight, float altitude = EYE_ALTITUDE);

/**
 * @brief The share of sunlight that gets through the air of @p sky, compared with a sun straight over the eye.
 *
 * @param sky      Gives the sun's elevation and the haze.
 * @param altitude How high above sea level the light arrives.
 * @return For each color channel, 1 at the zenith.
 */
glm::vec3 sunTransmittance(const SkySettings& sky, float altitude = EYE_ALTITUDE);

/**
 * @brief The sun's illuminance above the atmosphere, which lights the sky.
 *
 * Light that comes straight down through the air arrives as `sky.lightColor` times `sky.lightIntensity`.
 *
 * @param sky Gives the sun's color and intensity and the haze.
 * @return For each color channel.
 */
glm::vec3 solarIlluminance(const SkySettings& sky);

/**
 * @brief The sun's color as it arrives in the scene.
 *
 * @param sky      Gives the sun's color and elevation and the haze.
 * @param altitude How high above sea level it arrives: at the scene, or up at its clouds.
 * @return `sky.lightColor` times sunTransmittance.
 */
glm::vec3 sunlight(const SkySettings& sky, float altitude = EYE_ALTITUDE);

} // namespace Vkm::Engine::Atmosphere

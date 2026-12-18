#pragma once

#include <array>
#include <cstdint>
#include <tuple>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief One long wave that gameplay sends across the water, with a straight crest that gets lower toward both ends. Each Water shows it by its share of the waves.
 */
struct WaveSurge {
    glm::vec2 center     = glm::vec2(0.0f);  ///< The middle of the crest, as world X and Z.
    glm::vec2 direction  = {0.0f, 1.0f};     ///< On the XZ plane. Zero means no surge.
    float     height     = 0.0f;             ///< Meters from the still water to the crest. 0 means no surge.
    float     halfWidth  = 1.0f;             ///< Meters from the crest to level water, in the direction it rolls.
    float     halfLength = 4.0f;             ///< Meters from the middle of the crest to each end.
};

/// The settings that decide the form of the waves. Waves of equal shape share one swell.
struct WaveShape {
    float    windSpeed     = 8.0f;
    float    windDirection = 0.0f;
    float    fetch         = 100.0f;
    float    depth         = 0.0f;
    float    spread        = 0.5f;
    float    choppiness    = 0.7f;
    float    heightScale   = 1.0f;
    float    minWavelength = 2.0f;
    float    maxWavelength = 200.0f;
    uint32_t seed          = 1;

    bool operator==(const WaveShape& other) const;
    bool operator!=(const WaveShape& other) const { return !(*this == other); }
};

/**
 * @brief The waves of the scene, which the wind makes. They move each Water by its share of them (Water::waves).
 */
struct WaveSettings {
    static constexpr uint32_t MAX_SURGES      = 4;
    static constexpr float    SHORTEST_RIPPLE = 0.03f;  ///< In meters. Waves between this and minWavelength only change the light and the foam of the surface.
    static constexpr float    DETAIL_SCALE    = 8.0f;   ///< How many meters one repeat of the water's material maps covers.

    WaveShape shape;

    glm::vec2 calmCenter  = glm::vec2(0.0f);
    float     calmRadius  = 0.0f;
    float     stillRadius = 0.0f;

    std::array<WaveSurge, MAX_SURGES> surges{};  ///< Set by gameplay. Not saved.
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::WaveShape)
    VKM_F(windSpeed, 0.0f, 40.0f, "Measured ten meters up; the waves' energy grows nearly with its square")
    VKM_F(windDirection, -360.0f, 360.0f, "Degrees round from +Z toward +X: the way the waves roll")
    VKM_F(fetch, 0.1f, 2000.0f, "Kilometers of open water the wind has blown over")
    VKM_F(depth, 0.0f, 500.0f, "Water under the waves: shallower slows them and flattens the long ones; 0 is deep")
    VKM_F(spread, 0.0f, 1.0f, "0 every wave rolls with the wind, 1 from all ahead of it")
    VKM_F(choppiness, 0.0f, 1.0f, "0 round swells, 1 crests drawn to a point")
    VKM_F(heightScale, 0.0f, 10.0f, "Scales the heights the spectrum gives")
    VKM_F(minWavelength, 0.1f, 1000.0f, "Shorter are ripples, drawn per pixel; water's vertices lie half of it apart")
    VKM_F(maxWavelength, 0.2f, 5000.0f, "The longest wave")
    VKM_F(seed, 0.0f, 1000000.0f, "Which waves and ripples: their heights and phases")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::WaveSettings)
    VKM_F(shape, "What the waves are made from: their spectrum, swell and ripples")
    VKM_F(calmCenter, -100000.0f, 100000.0f, "World X and Z where the waves are whole")
    VKM_F(calmRadius, 0.0f, 100000.0f, "Past it the waves begin to fade")
    VKM_F(stillRadius, 0.0f, 100000.0f, "Where they are gone; inside the calm radius never")
VKM_REFLECT_END()

namespace Vkm::Engine {

// Every reflected field, so a new field is compared as soon as it is saved.
inline bool WaveShape::operator==(const WaveShape& other) const {
    constexpr auto fields = Reflect::Traits<WaveShape>::fields();
    return std::apply([&](const auto&... f) { return ((this->*(f.ptr) == other.*(f.ptr)) && ...); }, fields);
}

} // namespace Vkm::Engine

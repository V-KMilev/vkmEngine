#pragma once

#include <optional>

#include "base/reflect/reflect.h"
#include "ecs/settings/weather_settings.h"

namespace Vkm::Engine {

/**
 * @brief How a scene's weather changes by itself: how long each one stays, and how often each preset comes beside the others.
 *
 * WeatherSystem draws the next one and asks for it (WeatherSettings::set). The same one may be drawn again, so its chance beside the others is its share of the time. See docs/weather.md.
 */
struct WeatherChances {
    float minutes = 0.0f;

    float clear     = 1.0f;
    float cloudy    = 1.0f;
    float fog       = 0.2f;
    float rain      = 0.5f;
    float storm     = 0.2f;
    float hurricane = 0.0f;
    float snow      = 0.0f;
    float blizzard  = 0.0f;
    float sandstorm = 0.0f;

    /**
     * @brief Draw a preset by the chances.
     *
     * @param chance At least 0 and less than 1, as Math::Random::value() gives it.
     * @return None when no preset has a chance.
     */
    std::optional<WeatherPreset> draw(float chance) const;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::WeatherChances)
    VKM_F(minutes, 0.0f, 1440.0f, "How many minutes each weather stays, also one that the game asked for, until the next is picked at random from those below. 0: it never changes by itself")
    VKM_F(clear, 0.0f, 1.0f, "How often the sky is clear, beside the others: 0 never")
    VKM_F(cloudy, 0.0f, 1.0f, "How often it is cloudy and dry, beside the others: 0 never")
    VKM_F(fog, 0.0f, 1.0f, "How often fog lies, beside the others: 0 never")
    VKM_F(rain, 0.0f, 1.0f, "How often it rains, beside the others: 0 never")
    VKM_F(storm, 0.0f, 1.0f, "How often a storm comes, beside the others: 0 never")
    VKM_F(hurricane, 0.0f, 1.0f, "How often a hurricane comes, beside the others: 0 never")
    VKM_F(snow, 0.0f, 1.0f, "How often it snows, beside the others: 0 never")
    VKM_F(blizzard, 0.0f, 1.0f, "How often a blizzard comes, beside the others: 0 never")
    VKM_F(sandstorm, 0.0f, 1.0f, "How often a sandstorm comes, beside the others: 0 never")
VKM_REFLECT_END()

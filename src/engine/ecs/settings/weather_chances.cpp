#include "ecs/settings/weather_chances.h"

#include <cstddef>
#include <iterator>
#include <numeric>

namespace Vkm::Engine {

std::optional<WeatherPreset> WeatherChances::draw(float chance) const {
    // By WeatherPreset.
    const float often[] = {clear, cloudy, fog, rain, storm, hurricane, snow, blizzard, sandstorm};
    static_assert(std::size(often) == static_cast<size_t>(WeatherPreset::Count));

    std::optional<WeatherPreset> drawn;
    float left = chance * std::accumulate(std::begin(often), std::end(often), 0.0f);
    for (size_t i = 0; i < std::size(often) && left >= 0.0f; ++i) {
        if (often[i] <= 0.0f) continue;
        drawn = static_cast<WeatherPreset>(i);
        left -= often[i];
    }
    return drawn;
}

} // namespace Vkm::Engine

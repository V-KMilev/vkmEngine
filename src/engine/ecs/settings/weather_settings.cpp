#include "ecs/settings/weather_settings.h"

#include <cmath>
#include <iterator>
#include <tuple>

namespace Vkm::Engine {

namespace {

struct Preset {
    float     clouds, fog, rain, snow, snowDepth, ice, lightning, windSpeed, gusts;
    glm::vec3 fogColor;
};

constexpr glm::vec3 WHITE = {1.0f, 1.0f, 1.0f};
constexpr glm::vec3 SAND  = {0.95f, 0.66f, 0.36f};

// By WeatherPreset.
constexpr Preset PRESETS[] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,  0.5f, WHITE},
    {0.6f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4.0f,  0.5f, WHITE},
    {0.6f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,  0.5f, WHITE},
    {1.0f, 0.0f, 0.6f, 0.0f, 0.0f, 0.0f, 0.0f, 6.0f,  0.5f, WHITE},
    {1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.8f, 16.0f, 0.8f, WHITE},
    {1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.4f, 45.0f, 0.8f, WHITE},
    {1.0f, 0.0f, 0.0f, 0.6f, 0.2f, 0.7f, 0.0f, 3.0f,  0.5f, WHITE},
    {1.0f, 0.0f, 0.0f, 1.0f, 0.5f, 1.0f, 0.0f, 25.0f, 0.8f, WHITE},
    {0.3f, 0.7f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 22.0f, 0.8f, SAND},
};
static_assert(std::size(PRESETS) == static_cast<size_t>(WeatherPreset::Count));

// Exactly what the two are where they are alike, which a weighted sum of them is not.
float between(float from, float to, float share) {
    return from + (to - from) * share;
}

} // namespace

void WeatherSettings::set(WeatherPreset preset) {
    const Preset& of = PRESETS[static_cast<size_t>(preset)];
    clouds    = of.clouds;
    fog       = of.fog;
    rain      = of.rain;
    snow      = of.snow;
    snowDepth = of.snowDepth;
    ice       = of.ice;
    lightning = of.lightning;
    windSpeed = of.windSpeed;
    gusts     = of.gusts;
    fogColor  = of.fogColor;
}

std::optional<WeatherPreset> WeatherSettings::preset() const {
    WeatherSettings other = *this;
    for (size_t i = 0; i < std::size(PRESETS); ++i) {
        const auto preset = static_cast<WeatherPreset>(i);
        other.set(preset);
        // A preset whose fog was given a tint of its own is still that preset.
        other.fogColor = fogColor;
        if (other == *this) return preset;
    }
    return std::nullopt;
}

std::string_view WeatherSettings::limit() {
    windDirection = std::fmod(windDirection, 360.0f);
    std::string_view spoilt;
    const auto mend = [&](const auto& field) {
        // Only what is no number differs from itself.
        if (Reflect::same(this->*(field.ptr), this->*(field.ptr))) return;
        this->*(field.ptr) = WeatherSettings{}.*(field.ptr);
        spoilt = field.name;
    };
    std::apply([&](const auto&... field) { (mend(field), ...); }, Reflect::Traits<WeatherSettings>::fields());
    Reflect::clampToRanges(*this);
    return spoilt;
}

glm::vec2 WeatherSettings::windVelocity() const {
    const float angle = glm::radians(windDirection);
    return windSpeed * glm::vec2(std::sin(angle), std::cos(angle));
}

WeatherSettings WeatherSettings::mix(const WeatherSettings& from, const WeatherSettings& to, float share) {
    const glm::vec2 velocity = glm::mix(from.windVelocity(), to.windVelocity(), share);

    WeatherSettings mixed = to;
    mixed.windSpeed = glm::length(velocity);
    // Still air keeps the direction it is turning to.
    if (mixed.windSpeed > 0.0f) mixed.windDirection = glm::degrees(std::atan2(velocity.x, velocity.y));
    mixed.gusts     = between(from.gusts, to.gusts, share);
    mixed.clouds    = between(from.clouds, to.clouds, share);
    mixed.fog       = between(from.fog, to.fog, share);
    mixed.rain      = between(from.rain, to.rain, share);
    mixed.snow      = between(from.snow, to.snow, share);
    mixed.snowDepth = between(from.snowDepth, to.snowDepth, share);
    mixed.ice       = between(from.ice, to.ice, share);
    mixed.lightning = between(from.lightning, to.lightning, share);

    // Where there is no fog, its shape is that of the one that comes or goes.
    const WeatherSettings& before = from.fog > 0.0f ? from : to;
    const WeatherSettings& after  = to.fog > 0.0f ? to : from;
    mixed.fogHeight  = between(before.fogHeight, after.fogHeight, share);
    mixed.fogFalloff = between(before.fogFalloff, after.fogFalloff, share);
    mixed.fogIndoors = between(before.fogIndoors, after.fogIndoors, share);
    mixed.fogColor   = before.fogColor + (after.fogColor - before.fogColor) * share;
    return mixed;
}

} // namespace Vkm::Engine

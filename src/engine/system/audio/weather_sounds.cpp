#include "system/audio/weather_sounds.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include "vkm_platform/threading/thread_pool.h"

#include "base/math/damp.h"
#include "base/math/random.h"
#include "core/frame/weather/weather_data.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"

namespace Vkm::Engine {

namespace {

constexpr float LOUDEST_WIND = 45.0f;    ///< In m/s, a hurricane's. A stronger one is no louder.
constexpr float WIND_FOLLOWS = 2.0f;     ///< How fast the sound follows the gusts, per second (Math::damp). So no lull cuts a hole into it.
constexpr float LOUD_THUNDER = 600.0f;   ///< In meters, up to which a thunder is at its loudest. From there its power falls with the distance, as a bolt is a line and no point.
constexpr float BANGS        = 1800.0f;  ///< In meters, up to which a thunder bangs. One from farther off rumbles.

float gainOfRain(const WeatherData& weather) {
    // A drizzle is heard too, and a downpour is not ten times as loud.
    return weather.now.sound * std::sqrt(weather.rain.fall);
}

float strengthAt(const Wind& wind, const glm::vec3& ear) {
    return std::min(glm::length(wind.at({ear.x, ear.z})) / LOUDEST_WIND, 1.0f);
}

// From the ear to where the sound of a strike comes from: a bolt's from low over the ground, a flash's from the clouds.
glm::vec3 wayTo(const Lightning::Strike& strike, const glm::vec3& ear) {
    const glm::vec2 across = strike.from({ear.x, ear.z});
    return {across.x, strike.falls ? 0.1f * Clouds::FOOT : Clouds::FOOT, across.y};
}

} // namespace

WeatherSounds::Recordings WeatherSounds::read() {
    Recordings recordings;
    const auto add = [&](const auto& names) {
        for (const char* name : names) recordings.emplace(name, readSound(AssetFolder::engine(), name));
    };
    add(EngineSounds::LOOPS);
    add(EngineSounds::THUNDER_NEAR);
    add(EngineSounds::THUNDER_FAR);
    return recordings;
}

bool WeatherSounds::sounds(const WeatherData& weather) const {
    if (!m_coming.empty()) return true;
    return weather.now.sound > 0.0f && (weather.rain.fall > 0.0f || weather.wind.blows() || weather.lightning.often > 0.0f);
}

void WeatherSounds::follow(
    Audio::Device& device,
    const WeatherData& weather,
    float deltaTime,
    const Ear& ear
) {
    if (!sounds(weather)) {
        stop(device);
        return;
    }
    if (!m_recordings.valid()) {
        std::packaged_task<Recordings()> reads(&WeatherSounds::read);
        m_recordings = reads.get_future().share();
        Platform::addTask(std::move(reads));
    }
    if (m_recordings.wait_for(std::chrono::seconds::zero()) != std::future_status::ready) return;

    const float rain = weather.now.rain;
    Audio::VoiceParams params;
    params.loop    = true;
    params.spatial = false;
    params.bus     = ear.bus;
    // It was recorded indoors, so nothing muffles it further.
    params.volume = ear.loudness * ear.roofed * std::sqrt(rain);
    loop(device, EngineSounds::RAIN_ROOF, params);

    params.occlusion = ear.sheltered;
    // The single drops give way to the roar as it rains harder. The power of the two together grows as the rain does.
    params.volume = ear.loudness * std::sqrt(rain * (1.0f - rain));
    loop(device, EngineSounds::RAIN, params);
    params.volume = ear.loudness * rain;
    loop(device, EngineSounds::DOWNPOUR, params);

    const float blows = strengthAt(weather.wind, ear.position);

    m_blows       = glm::mix(m_blows, blows, Math::damp(WIND_FOLLOWS, deltaTime));
    params.volume = ear.loudness * m_blows;
    params.pitch  = 0.85f + 0.3f * m_blows;
    loop(device, EngineSounds::WIND, params);

    thunder(device, weather, ear);
}

void WeatherSounds::loop(Audio::Device& device, const char* name, const Audio::VoiceParams& params) {
    Audio::VoiceId& voice = m_loops[name];
    if (params.volume <= 0.0f) {
        device.stopVoice(voice);
        voice = 0;
    } else if (device.isVoiceActive(voice)) {
        device.updateVoice(voice, params);
    } else {
        voice = device.play(m_recordings.get().at(name), params);
    }
}

void WeatherSounds::thunder(Audio::Device& device, const WeatherData& weather, const Ear& ear) {
    const Lightning::Strike& strike = weather.lightning.strike;
    if (strike.stretch >= 0 && strike.stretch != m_heard) {
        m_heard = strike.stretch;
        m_coming.push_back(strike);
    }

    const auto inTurn  = [&](const auto& names) { return names[m_claps++ % names.size()]; };
    const auto arrives = [&](const Lightning::Strike& coming) {
        const glm::vec3 way  = wayTo(coming, ear.position);
        const float     away = glm::length(way);
        if (weather.seconds < coming.start + static_cast<double>(away / Lightning::SOUND)) return false;
        const char* name = away < BANGS ? inTurn(EngineSounds::THUNDER_NEAR) : inTurn(EngineSounds::THUNDER_FAR);
        Audio::VoiceParams params;
        params.volume      = ear.loudness * std::min(std::sqrt(LOUD_THUNDER / away), 1.0f);
        params.pitch       = Math::Random::range(0.8f, 1.2f);
        params.bus         = ear.bus;
        params.occlusion   = ear.sheltered;
        params.position    = ear.position + way;
        params.maxDistance = params.minDistance;  // It is as loud as said above, and comes from its side.
        device.play(m_recordings.get().at(name), params);
        return true;
    };
    m_coming.erase(std::remove_if(m_coming.begin(), m_coming.end(), arrives), m_coming.end());
}

void WeatherSounds::stop(Audio::Device& device) {
    for (const auto& [name, voice] : m_loops) device.stopVoice(voice);
    m_loops.clear();
    m_coming.clear();
    m_blows = 0.0f;
}

} // namespace Vkm::Engine

#pragma once

#include <cstddef>
#include <cstdint>
#include <future>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_audio/device.h"

#include "core/frame/weather/lightning.h"
#include "resource/asset/audio_clip_asset.h"

namespace Vkm::Engine {

struct WeatherData;

/**
 * @brief The sounds of the scene's weather: the rain and the wind, which loop and have no place, and the thunder, which follows each flash by the time that its sound takes.
 *
 * The recordings are the engine's (EngineSounds). They are read off the frame when a weather first sounds, and then kept.
 */
class WeatherSounds {
    public:
        WeatherSounds() = default;
        ~WeatherSounds() = default;

        WeatherSounds(const WeatherSounds& other) = delete;
        WeatherSounds& operator=(const WeatherSounds& other) = delete;

        WeatherSounds(WeatherSounds && other) = delete;
        WeatherSounds& operator=(WeatherSounds && other) = delete;

    public:
        /// Where and how the weather is heard in one frame.
        struct Ear {
            glm::vec3    position  = glm::vec3(0.0f);
            float        loudness  = 1.0f;  ///< AcousticsSettings::weather.
            float        sheltered = 0.0f;  ///< How far walls and a roof keep the weather's sound off, 0 in the open to 1 indoors.
            float        roofed    = 0.0f;  ///< How loud the rain drums on a roof over it, 0 under none to 1 right under one.
            Audio::BusId bus       = 0;
        };

        /**
         * @brief Bring the sounds up to this frame's weather.
         *
         * @param device    Plays them.
         * @param weather   The scene's.
         * @param deltaTime The length of the frame in seconds.
         * @param ear       Who hears it.
         */
        void follow(Audio::Device& device, const WeatherData& weather, float deltaTime, const Ear& ear);

        /// Fade the loops out and drop the thunder that is on its way.
        void stop(Audio::Device& device);

        /// Whether the weather makes any sound, or a thunder is on its way.
        bool sounds(const WeatherData& weather) const;

    private:
        using Recordings = std::unordered_map<std::string_view, AudioClipAsset>;  ///< By their names in EngineSounds.

        static Recordings read();

        /// Start, change or end the loop of the recording @p name, whose gain is @p params.volume.
        void loop(Audio::Device& device, const char* name, const Audio::VoiceParams& params);

        /// Note a strike that has begun, and play every thunder that has reached the ear.
        void thunder(Audio::Device& device, const WeatherData& weather, const Ear& ear);

    private:
        std::shared_future<Recordings>                       m_recordings;
        std::unordered_map<std::string_view, Audio::VoiceId> m_loops;         ///< By their recordings' names. A silent one is 0.
        float                                                m_blows = 0.0f;  ///< How strong the wind is heard, 0 to 1, as it follows the gusts.
        int64_t                                              m_heard = -1;    ///< The Lightning::Strike::stretch of the last strike noted.
        std::vector<Lightning::Strike>                       m_coming;        ///< Those whose thunder is on its way.
        size_t                                               m_claps = 0;     ///< How many thunders have been played.
};

} // namespace Vkm::Engine

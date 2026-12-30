#pragma once

#include "ecs/settings/weather_settings.h"
#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/**
 * @brief The harbor's wind: a gust every `every` seconds from `first` on, which rises for `warning` seconds and then blows for `length`.
 *
 * It asks the scene's weather for each gust, so the trees and the smoke bow in it, and the scene says which way the wind blows. Each lamp lit brings the storm nearer with the next gust: its clouds and its lightning first, and its rain from half of the lamps on. A gust takes `cost` seconds from a flame in the open. A flame with a body within `shelter` meters of it toward the wind is in the lee, and loses nothing. Its entity's AudioSource is played as each warning starts.
 */
class Wind : public Engine::Behavior<Wind> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;

        /// Whether a gust is on its way or blowing: from its warning to its end.
        bool warned() const { return phase() >= 0.0f && phase() < warning + length; }

        /// Whether a gust blows now.
        bool blowing() const { return phase() >= warning && phase() < warning + length; }

        /// The way the wind blows, level, of length 1; none in still air.
        glm::vec3 toward() const;

    public:
        float first   = 8.0f;
        float every   = 15.0f;
        float warning = 1.5f;
        float length  = 2.0f;
        float speed   = 16.0f;
        float cost    = 4.0f;
        float shelter = 4.0f;

    private:
        /// Seconds since the warning of the latest gust began, or -1 before the first.
        float phase() const;

        /**
         * @brief Ask the scene for the harbor's weather.
         *
         * @param windSpeed In m/s.
         * @param seconds   How long the weather takes to become it.
         */
        void ask(float windSpeed, float seconds);

    private:
        bool                    m_risen = false;  ///< A gust is on its way or blows, and was asked for.
        float                   m_storm = 0.0f;   ///< How near the storm is, 0 to 1.
        Engine::WeatherSettings m_calm;           ///< As the scene has it between two gusts.
        Engine::WeatherSettings m_asked;          ///< What was asked for last.
};

} // namespace Town

VKM_BEHAVIOR(::Town::Wind)
    VKM_F(first, 0.0f, 120.0f, "Seconds into the level that the first gust blows")
    VKM_F(every, 1.0f, 120.0f, "Seconds from one gust to the next")
    VKM_F(warning, 0.0f, 10.0f, "Seconds that a gust is heard rising before it blows")
    VKM_F(length, 0.0f, 10.0f, "Seconds a gust blows")
    VKM_F(speed, 0.0f, 40.0f, "How fast a gust blows, meters a second")
    VKM_F(cost, 0.0f, 30.0f, "Seconds of flame a gust takes in the open")
    VKM_F(shelter, 0.0f, 20.0f, "How near a body toward the wind gives the lee, meters")
VKM_REFLECT_END()

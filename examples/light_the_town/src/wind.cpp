#include "wind.h"

#include <algorithm>
#include <cmath>

#include "base/math/axes.h"
#include "core/frame/bench_events.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/weather_course.h"

#include "round.h"

using namespace Vkm::Engine;

namespace Town {

void Wind::onStart() {
    m_calm = m_asked = scene().environment().weather;
    // The bench times the harbor at its worst, which a round reaches lamp by lamp, and in a winter, which no round has.
    subscribe([this](const BenchViewEvent& view) {
        if (view.view != "storm" && view.view != "snow") return;
        m_storm = view.view == "storm" ? 1.0f : 0.0f;
        if (view.view == "snow") m_calm.set(WeatherPreset::Blizzard);
        ask(m_calm.windSpeed, 0.0f);
        scene().state<WeatherForecast>().atOnce = true;
    });
}

void Wind::onUpdate(float) {
    if (warned() == m_risen) return;
    m_risen = !m_risen;
    // Each lamp lit brings the storm nearer, and it comes in with the gusts.
    const Round* round = findInScene<Round>();
    if (round && round->lamps() > 0) m_storm = std::max(m_storm, static_cast<float>(round->lit()) / static_cast<float>(round->lamps()));
    // Somebody else has set it since the last gust, such as whoever edits the scene while it plays.
    const WeatherSettings& weather = scene().environment().weather;
    if (!(weather == m_asked)) {
        const float calm = m_calm.windSpeed;
        m_calm = weather;
        // Its wind may still be the gust's.
        if (weather.windSpeed == m_asked.windSpeed) m_calm.windSpeed = calm;
    }
    ask(m_risen ? std::max(speed, m_calm.windSpeed) : m_calm.windSpeed, m_risen ? warning : length);
    AudioSource* gust = tryGet<AudioSource>();
    if (gust && m_risen) gust->playing = true;
}

void Wind::ask(float windSpeed, float seconds) {
    WeatherSettings worst = m_calm;
    worst.set(WeatherPreset::Storm);
    WeatherSettings& weather = scene().environment().weather;
    weather               = WeatherSettings::mix(m_calm, worst, m_storm);
    weather.rain          = glm::mix(m_calm.rain, worst.rain, std::max(2.0f * m_storm - 1.0f, 0.0f));  // From half of the lamps on.
    weather.windSpeed     = windSpeed;
    weather.changeSeconds = seconds;
    m_asked = weather;
}

glm::vec3 Wind::toward() const {
    const glm::vec2 blows = m_asked.windVelocity();
    return Math::leveled(glm::vec3(blows.x, 0.0f, blows.y));
}

float Wind::phase() const {
    const float since = static_cast<float>(playTime()) - (first - warning);
    return since < 0.0f ? -1.0f : std::fmod(since, every);
}

} // namespace Town

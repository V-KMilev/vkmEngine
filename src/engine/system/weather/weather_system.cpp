#define VKM_LOG_CATEGORY "WEATHER"

#include "system/weather/weather_system.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "vkm_log/logger.h"

#include "base/event/event_bus.h"
#include "base/math/random.h"
#include "base/profiler.h"
#include "core/clock.h"
#include "core/frame/weather/weather_data.h"
#include "core/host_chrome.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/weather_course.h"
#include "net/net_role.h"
#include "net/net_session.h"
#include "system/weather/weather_events.h"

namespace Vkm::Engine {

namespace {

struct WeatherTold {
    std::optional<double> change;          ///< The last one's WeatherCourse::start.
    int64_t               strike = -1;     ///< The last one's Lightning::Strike::stretch.
    bool                  spoilt = false;  ///< Whether the log has said that a value was no number.
};

// As if it had always been so.
WeatherCourse settled(const WeatherSettings& weather, double seconds, const glm::dvec2& travel) {
    return {weather, weather, seconds, travel, WeatherGround::under(weather)};
}

std::optional<WeatherPreset> drawNext(const WeatherChances& chances, double lasted) {
    if (chances.minutes <= 0.0f || lasted < 60.0 * chances.minutes) return std::nullopt;
    return chances.draw(Math::Random::value());
}

void follow(FrameContext& ctx, double seconds) {
    Environment& environment = ctx.scene.environment();
    WeatherSettings& asked = environment.weather;
    WeatherForecast& forecast = ctx.scene.state<WeatherForecast>();
    std::optional<WeatherCourse>& course = forecast.course;
    const bool decides = isAuthority(ctx.net.role());
    const bool atOnce  = std::exchange(forecast.atOnce, false);

    std::optional<WeatherPreset> drawn;
    if (course && decides && ctx.clock.isWorldPlayed()) drawn = drawNext(environment.weatherChances, seconds - course->start);
    if (drawn) asked.set(*drawn);
    const std::string_view spoilt = asked.limit();
    if (!spoilt.empty() && !std::exchange(ctx.scene.state<WeatherTold>().spoilt, true)) {
        LOG_WARNING("The weather's %.*s was set to what is no number, as by a division by zero, and is taken as it is by default", static_cast<int>(spoilt.size()), spoilt.data());
    }
    if (!course) {
        // The wind has blown since the clock began, which every end finds alike.
        course = settled(asked, seconds, glm::dvec2(asked.windVelocity()) * seconds);
        ++forecast.changes;
    } else if (!decides) {
        // The server decides the weather, whatever is asked for here.
        asked = course->to;
    } else if (course->to != asked || drawn || atOnce) {
        WeatherData before = WeatherData::on(*course, seconds);
        // Other seconds alone are no change of the weather.
        before.now.changeSeconds = asked.changeSeconds;
        // In the middle of play the world may wait for a mesh.
        const bool glides = !atOnce && (ctx.clock.isWorldPlayed() || ctx.clock.isWorldWaiting());
        course = glides
            ? WeatherCourse{before.now, asked, seconds, before.wind.travel, before.ground}
            : settled(asked, seconds, before.wind.travel);
        ++forecast.changes;
    }
    ctx.scene.state<WeatherData>() = WeatherData::on(*course, seconds);
}

void tell(FrameContext& ctx) {
    const WeatherCourse& course = *ctx.scene.state<WeatherForecast>().course;
    const WeatherData& weather = ctx.scene.state<WeatherData>();
    WeatherTold& told = ctx.scene.state<WeatherTold>();

    // A player who joins gets the last change too, however long it has been over.
    const bool changes = weather.now != course.to;
    if (changes && told.change != course.start) ctx.events.enqueue(WeatherChangeEvent{course.from, course.to});
    told.change = course.start;

    const Lightning::Strike& strike = weather.lightning.strike;
    if (strike.stretch < 0 || strike.stretch == told.strike) return;
    ctx.events.enqueue(LightningEvent{strike});
    told.strike = strike.stretch;
}

} // namespace

void WeatherSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("WeatherSystem");
    follow(ctx, advance(ctx));
    if (ctx.clock.isWorldPlayed()) tell(ctx);
}

void WeatherSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("WeatherSystem");
    follow(ctx, advance(ctx));
}

double WeatherSystem::advance(FrameContext& ctx) {
    if (const std::optional<float> previewed = ctx.chrome.previewSeconds(ctx.clock)) {
        m_previewed += *previewed;
    } else if (m_previewed > 0.0) {
        m_previewed = 0.0;
        // A course from the preview would begin later than the clock.
        ctx.scene.state<WeatherForecast>().course.reset();
    }
    return worldTime(ctx.net, ctx.clock) + m_previewed;
}

} // namespace Vkm::Engine

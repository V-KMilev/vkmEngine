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

namespace Vkm::Engine {

namespace {

WeatherCourse courseTo(const WeatherSettings& from, const WeatherSettings& to, double seconds, const glm::dvec2& travel, const Rain::Ground& ground) {
    return {from, to, seconds, travel, ground.wet, ground.pools};
}

void follow(FrameContext& ctx) {
    WeatherSettings& asked = ctx.scene.environment().weather;
    WeatherForecast& forecast = ctx.scene.state<WeatherForecast>();
    std::optional<WeatherCourse>& course = forecast.course;
    const double seconds = worldTime(ctx.net, ctx.clock);
    asked.limit();
    if (!course) {
        // As if it had always been so, which every end finds alike.
        course = courseTo(asked, asked, 0.0, glm::dvec2(0.0), Rain::Ground::under(asked.rain));
        ++forecast.changes;
    } else if (!decides) {
        // The server decides the weather, whatever is asked for here.
        asked = course->to;
    } else if (course->to != asked) {
        const WeatherData before = WeatherData::on(*course, seconds);
        course = ctx.clock.isWorldPlayed()
            ? courseTo(before.now, asked, seconds, before.wind.travel, before.rain.ground)
            : courseTo(asked, asked, seconds, before.wind.travel, Rain::Ground::under(asked.rain));
        ++forecast.changes;
    }
    ctx.scene.state<WeatherData>() = WeatherData::on(*course, seconds);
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

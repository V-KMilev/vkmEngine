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
#include "net/net_session.h"
#include "system/weather/weather_course.h"

namespace Vkm::Engine {

namespace {

// Scene::state: the course the scene's weather is on, none before its first moment.
struct Forecast {
    std::optional<WeatherCourse> course;
};

void follow(FrameContext& ctx) {
    const WeatherSettings& asked = ctx.scene.environment().weather;
    const double seconds = worldTime(ctx.net, ctx.clock);
    std::optional<WeatherCourse>& course = ctx.scene.state<Forecast>().course;
    if (!course) {
        course = WeatherCourse{asked, asked, seconds, glm::dvec2(0.0), Rain::Ground::under(asked.rain)};
    } else if (course->to != asked) {
        const WeatherData before = course->at(seconds);
        course = ctx.clock.isWorldPlayed()
            ? WeatherCourse{before.now, asked, seconds, before.wind.travel, before.rain.ground}
            : WeatherCourse{asked, asked, seconds, before.wind.travel, Rain::Ground::under(asked.rain)};
    }
    ctx.scene.state<WeatherData>() = course->at(seconds);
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

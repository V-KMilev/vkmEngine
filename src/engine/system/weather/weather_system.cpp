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

void follow(FrameContext& ctx) {
    WeatherSettings& asked = ctx.scene.environment().weather;
    WeatherForecast& forecast = ctx.scene.state<WeatherForecast>();
    std::optional<WeatherCourse>& course = forecast.course;
    const double seconds = worldTime(ctx.net, ctx.clock);
    asked.limit();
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

// The scene's weather: how it changes, and the wind that the CPU's side reads of it.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "base/event/event_bus.h"
#include "core/clock.h"
#include "core/frame/weather/weather_data.h"
#include "core/host_chrome.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/weather_chances.h"
#include "ecs/settings/weather_course.h"
#include "ecs/settings/weather_settings.h"
#include "system/weather/weather_events.h"
#include "system/weather/weather_system.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

WeatherSettings windy(float speed, float direction, float changeSeconds) {
    WeatherSettings weather;
    weather.windSpeed     = speed;
    weather.windDirection = direction;
    weather.changeSeconds = changeSeconds;
    return weather;
}

} // namespace

TEST("a scene begins in the weather it asks for, glides to another over its seconds, turns back from where it is, and while the world stands still is there at once") {
    constexpr int A_SECOND = 60;
    Game game;
    WeatherSettings& asked = game.scene().environment().weather;
    asked = windy(4.0f, 0.0f, 2.0f);
    const auto now = [&] { return game.scene().state<WeatherData>().now.windSpeed; };

    float begun = 0.0f, midway = 0.0f, there = 0.0f, turned = 0.0f;
    float step  = 0.0f;  // The most it changed in one tick.
    float last  = 4.0f;
    game.run(5 * A_SECOND, [&](int frame) {
        step = std::max(step, std::abs(now() - last));
        last = now();
        if (frame == 1) {
            begun = now();
            asked = windy(12.0f, 0.0f, 2.0f);
        }
        if (frame == 1 + A_SECOND) midway = now();
        if (frame == 1 + 2 * A_SECOND + 1) there = now();
        if (frame == 3 * A_SECOND) asked = windy(4.0f, 0.0f, 2.0f);
        if (frame == 4 * A_SECOND) asked = windy(12.0f, 0.0f, 2.0f);
        if (frame == 4 * A_SECOND + 1) turned = now();
    });
    CHECK(begun == 4.0f);
    CHECK_NEAR(midway, 8.0f, 0.25f);
    CHECK(there == 12.0f);
    CHECK_NEAR(turned, 8.0f, 0.25f);
    // The glide is steepest halfway, at one and a half times its mean.
    CHECK(step < 1.1f * 1.5f * 8.0f / (2 * A_SECOND));

    Game still;
    still.scene().environment().weather = windy(4.0f, 0.0f, 20.0f);
    float jumped = 0.0f;
    still.run(3, [&](int frame) {
        if (frame == 1) still.scene().environment().weather = windy(12.0f, 0.0f, 20.0f);
        if (frame == 2) jumped = still.scene().state<WeatherData>().now.windSpeed;
    }, 0);
    CHECK(jumped == 12.0f);

    // A world that waits for a mesh in the middle of play glides on.
    World waits;
    WeatherSystem system;
    WeatherSettings& wanted = waits.scene.environment().weather;
    wanted = windy(4.0f, 0.0f, 20.0f);
    system.update(waits);
    waits.clock.setWorldWaiting(true);
    wanted = windy(12.0f, 0.0f, 20.0f);
    system.update(waits);
    CHECK(waits.scene.state<WeatherData>().now.windSpeed == 4.0f);
}

TEST("a weather asked for at once in play is there as if it had always been so, with its ground, and the next one glides again") {
    World world;
    WeatherSystem system;
    WeatherSettings& asked = world.scene.environment().weather;
    system.update(world);
    asked.set(WeatherPreset::Snow);
    world.scene.state<WeatherForecast>().atOnce = true;
    system.update(world);
    const WeatherData& weather = world.scene.state<WeatherData>();
    CHECK(weather.now.snow == asked.snow);
    CHECK(weather.ground.deep == asked.snowDepth);
    asked.set(WeatherPreset::Clear);
    system.update(world);
    CHECK(weather.now.snow > 0.0f);
}

TEST("a host's preview of a still world moves the weather, but for its pause, tells nothing and draws nothing, and play begins on the world's clock") {
    constexpr int SHOWN = 300, PAUSED = 310, PLAYED = 320;  // The last frame of each.
    Game game;
    Environment& environment = game.scene().environment();
    HostChrome& chrome = game.engine().chrome();
    environment.weather.set(WeatherPreset::Storm);
    environment.weatherChances.minutes = 0.01f;
    environment.weatherChances.storm   = 0.0f;
    chrome.authoring                   = true;
    // Every frame then takes the longest step of a preview, a tenth of a second, however short the frame is.
    game.clock().setHostScale(1e9f);

    int told    = 0;
    bool struck = false;
    std::vector<WeatherData> seen(1);  // By the frame.
    game.events().subscribe<LightningEvent>([&](const LightningEvent&) { ++told; });
    game.events().subscribe<WeatherChangeEvent>([&](const WeatherChangeEvent&) { ++told; });
    game.run(PLAYED, [&](int frame) {
        seen.push_back(game.scene().state<WeatherData>());
        struck |= seen.back().lightning.strike.stretch >= 0;
        if (frame == SHOWN / 2) environment.weather.windSpeed = 20.0f;
        chrome.effectPreview.paused = frame >= SHOWN;
        if (frame >= PAUSED) game.clock().requestStep();
    }, 0);
    const auto blown = [&](int from, int to) { return glm::length(seen[to].wind.travel - seen[from].wind.travel); };
    CHECK_NEAR(seen[SHOWN].seconds - seen[1].seconds, 0.1 * (SHOWN - 1), 1e-3);
    CHECK_NEAR(blown(SHOWN - 100, SHOWN), 200.0, 0.1);
    CHECK(seen[PAUSED].seconds == seen[SHOWN].seconds);
    CHECK_NEAR(seen[PLAYED].seconds, game.clock().simTime(), 1e-9);
    CHECK(blown(PAUSED + 1, PLAYED) > 1.0);
    CHECK(struck);
    CHECK(told == 0);
    // Each weather that could be drawn has another wind.
    CHECK(environment.weather.windSpeed == 20.0f);
}

TEST("a weather that changes by itself draws each preset by its share of the chances, once the last one has stayed its minutes, also one that the game asked for") {
    WeatherChances chances;
    std::array<int, static_cast<size_t>(WeatherPreset::Count)> drawn{};
    constexpr int DRAWS = 2900;  // A thousand times what the chances add up to.
    for (int i = 0; i < DRAWS; ++i) {
        const std::optional<WeatherPreset> preset = chances.draw((static_cast<float>(i) + 0.5f) / static_cast<float>(DRAWS));
        if (preset) ++drawn[static_cast<size_t>(*preset)];
    }
    CHECK_NEAR(drawn[static_cast<size_t>(WeatherPreset::Cloudy)], 1000, 2);
    CHECK_NEAR(drawn[static_cast<size_t>(WeatherPreset::Storm)], 200, 2);
    CHECK(drawn[static_cast<size_t>(WeatherPreset::Snow)] == 0);
    chances.clear = chances.cloudy = chances.fog = chances.rain = chances.storm = 0.0f;
    CHECK(!chances.draw(0.5f));

    constexpr int A_SECOND = 60;
    Game game;
    Environment& environment = game.scene().environment();
    environment.weather.changeSeconds  = 0.5f;
    environment.weatherChances         = chances;
    environment.weatherChances.snow    = 1.0f;
    environment.weatherChances.minutes = 3.0f / 60.0f;
    std::optional<WeatherPreset> later;
    game.run(9 * A_SECOND, [&](int frame) {
        if (frame == 2 * A_SECOND) environment.weather.set(WeatherPreset::Rain);
        if (frame == 4 * A_SECOND) later = environment.weather.preset();
    });
    CHECK(later == WeatherPreset::Rain);
    CHECK(environment.weather.preset() == WeatherPreset::Snow);
    // The one it began in, the rain, and the snow twice.
    CHECK(game.scene().state<WeatherForecast>().changes == 4u);
}

TEST("a game hears once of each strike and of each change of its weather, and not of the weather it begins in, of one that is there at once or of other seconds alone") {
    constexpr int A_SECOND = 60;
    Game game;
    WeatherSettings& asked = game.scene().environment().weather;
    asked.set(WeatherPreset::Storm);
    std::vector<int64_t> struck, heard;
    std::vector<WeatherChangeEvent> changes;
    game.events().subscribe<LightningEvent>([&](const LightningEvent& event) { heard.push_back(event.strike.stretch); });
    game.events().subscribe<WeatherChangeEvent>([&](const WeatherChangeEvent& event) { changes.push_back(event); });
    game.run(40 * A_SECOND, [&](int frame) {
        const int64_t stretch = game.scene().state<WeatherData>().lightning.strike.stretch;
        if (stretch >= 0 && (struck.empty() || struck.back() != stretch)) struck.push_back(stretch);
        if (frame == 30 * A_SECOND) {
            asked.set(WeatherPreset::Fog);
            asked.changeSeconds = 1.0f;
        }
        if (frame == 33 * A_SECOND) asked.changeSeconds = 5.0f;
        if (frame == 36 * A_SECOND) {
            asked.set(WeatherPreset::Rain);
            game.scene().state<WeatherForecast>().atOnce = true;
        }
        if (frame == 38 * A_SECOND) {
            asked.set(WeatherPreset::Clear);
            asked.changeSeconds = 0.0f;
        }
    });
    CHECK(struck.size() > 1u);
    CHECK(heard == struck);
    REQUIRE(changes.size() == 1u);
    CHECK(changes[0].from.preset() == WeatherPreset::Storm);
    CHECK(changes[0].to.preset() == WeatherPreset::Fog);
}

TEST("a weather asked for past its ranges is the nearest one in them, and its wind may be turned on without end") {
    World world;
    WeatherSystem system;
    WeatherSettings& asked = world.scene.environment().weather;
    asked.rain          = 3.0f;
    asked.clouds        = -1.0f;
    asked.windSpeed     = 5.0f;
    asked.windDirection = 725.0f;
    asked.fogColor      = {4.0f, -2.0f, 0.5f};
    system.update(world);
    CHECK(asked.rain == 1.0f);
    CHECK(asked.clouds == 0.0f);
    CHECK(asked.fogColor == glm::vec3(1.0f, 0.0f, 0.5f));
    CHECK_NEAR(asked.windDirection, 5.0f, 1e-3f);
    CHECK(world.scene.state<WeatherData>().now.rain == 1.0f);
    CHECK(world.scene.state<WeatherForecast>().changes == 1u);
    system.update(world);
    CHECK(world.scene.state<WeatherForecast>().changes == 1u);
}

TEST("a value of the weather that is no number is what it is by default, and the log names it once, however often it is set") {
    World world;
    WeatherSystem system;
    WeatherSettings& asked = world.scene.environment().weather;
    constexpr float NO_NUMBER = std::numeric_limits<float>::quiet_NaN();
    for (int frame = 0; frame < 3; ++frame) {
        asked.set(WeatherPreset::Rain);
        asked.windDirection = NO_NUMBER;
        asked.fogColor.y    = NO_NUMBER;
        system.update(world);
    }
    WeatherSettings meant;
    meant.set(WeatherPreset::Rain);
    CHECK(asked == meant);
    CHECK(world.scene.state<WeatherData>().now == meant);
    CHECK(world.scene.state<WeatherForecast>().changes == 1u);
    CHECK(countInLog("no number") == 1u);
}

TEST("the air has moved by as much as the wind blew, whenever it is asked, through a change that turns the wind round") {
    WeatherCourse course;
    course.from   = windy(6.0f, 30.0f, 0.0f);
    course.to     = windy(15.0f, 200.0f, 7.0f);
    course.start  = 100.0;
    course.travel = {5.0, -3.0};

    // The middle of each step stands for all of it.
    constexpr double STEP = 0.001;
    glm::dvec2 blown = course.travel;
    double apart = 0.0;
    for (int i = 0; i < 12000; ++i) {
        const double begins = course.start + i * STEP;
        apart = std::max(apart, glm::distance(WeatherData::on(course, begins).wind.travel, blown));
        blown += STEP * glm::dvec2(WeatherData::on(course, begins + 0.5 * STEP).wind.velocity);
    }
    CHECK(apart < 1e-3);
    CHECK(WeatherData::on(course, 99.0).now == WeatherData::on(course, 100.0).now);
    CHECK(WeatherData::on(course, 107.0).now == course.to);
}

TEST("the clouds drift on a still day and faster with the wind, and gather over the seconds of the change") {
    WeatherCourse course;
    course.from      = windy(0.0f, 0.0f, 0.0f);
    course.to        = windy(10.0f, 90.0f, 8.0f);
    course.to.clouds = 0.8f;
    course.start     = 100.0;
    const auto drift = [&](double seconds) { return WeatherData::on(course, seconds + 1.0).clouds.travel - WeatherData::on(course, seconds).clouds.travel; };
    const glm::dvec2 still = drift(50.0);
    CHECK(glm::length(still) > 1.0);
    // The wind blows toward +X.
    CHECK(drift(200.0).x > still.x + 10.0);
    CHECK_NEAR(drift(200.0).y, still.y, 1e-3);
    CHECK(WeatherData::on(course, 100.0).clouds.cover == 0.0f);
    CHECK_NEAR(WeatherData::on(course, 104.0).clouds.cover, 0.4f, 1e-4f);
    CHECK(WeatherData::on(course, 108.0).clouds.cover == 0.8f);

    // The sky draws its clouds anew for any other cover, so a change of the wind alone leaves it as it is, to the bit.
    course.from.clouds = course.to.clouds = 0.45f;
    int others = 0;
    for (int i = 0; i <= 100; ++i) others += WeatherData::on(course, 100.0 + 0.08 * i).clouds.cover != 0.45f;
    CHECK(others == 0);
}

TEST("in a change the clouds close before it rains or snows, and it ends before they open, also when it turns back on its way") {
    WeatherSettings clear, storm, snowy, shower;
    storm.set(WeatherPreset::Storm);
    snowy.set(WeatherPreset::Snow);
    shower.rain = 1.0f;  // It asks for no clouds, and brings them.

    int open = 0, early = 0;
    const auto run = [&](const WeatherCourse& course) {
        bool fallen = !course.ground.isBare();
        for (double past = 0.0; past < static_cast<double>(course.to.changeSeconds); past += 0.05) {
            const WeatherData weather = WeatherData::on(course, course.start + past);
            fallen |= weather.falls();
            open   += weather.falls() && weather.clouds.cover < 0.999f;
            early  += !fallen && !weather.ground.isBare();
        }
    };
    float jump = 0.0f;
    const std::pair<WeatherSettings, WeatherSettings> changes[] = {{clear, storm}, {clear, snowy}, {clear, shower}, {storm, clear}};
    for (const auto& [from, to] : changes) {
        const WeatherCourse course{from, to, 100.0, glm::dvec2(0.0), WeatherGround::under(from)};
        run(course);
        for (double seconds = 101.0; seconds < 120.0; ++seconds) {
            const WeatherData midway = WeatherData::on(course, seconds);
            const WeatherCourse back{midway.now, from, seconds, midway.wind.travel, midway.ground};
            jump = std::max(jump, std::abs(WeatherData::on(back, seconds).clouds.cover - midway.clouds.cover));
            run(back);
        }
    }
    CHECK(open == 0);
    CHECK(early == 0);
    CHECK(jump < 1e-3f);
}

TEST("a preset sets the weather and leaves the wind's direction and the seconds, and is known again until a value but the fog's color moves") {
    WeatherSettings weather = windy(3.0f, 120.0f, 7.0f);
    CHECK(!weather.preset());
    for (size_t i = 0; i < static_cast<size_t>(WeatherPreset::Count); ++i) {
        const auto preset = static_cast<WeatherPreset>(i);
        weather.set(preset);
        CHECK(weather.preset() == preset);
    }
    CHECK(weather.windDirection == 120.0f);
    CHECK(weather.changeSeconds == 7.0f);
    CHECK(WeatherSettings{}.preset() == WeatherPreset::Clear);
    weather.fogColor = {0.6f, 0.5f, 0.4f};
    CHECK(weather.preset());
    weather.set(WeatherPreset::Fog);
    CHECK(weather.fogColor == glm::vec3(1.0f));
    weather.rain += 0.1f;
    CHECK(!weather.preset());
}

TEST("rain comes from clouds, wets the ground in seconds and fills its puddles over minutes, and they outlast the wet once it stops, and dry up") {
    WeatherCourse course;
    course.from.changeSeconds = course.to.changeSeconds = 0.0f;
    course.to.rain            = 1.0f;
    CHECK(WeatherData::on(course, 0.0).clouds.cover == 1.0f);
    const auto ground = [&](double seconds) { return WeatherData::on(course, seconds).ground; };
    CHECK(ground(0.0).wet == 0.0f);
    CHECK(ground(15.0).wet > 0.9f);
    CHECK(ground(15.0).pools < 0.4f);
    CHECK(ground(180.0).pools > 0.9f);
    // The lightest rain wets it whole too, if it lasts.
    WeatherSettings drizzle;
    drizzle.rain = 0.1f;
    CHECK(WeatherGround::under(drizzle).wet == 1.0f);

    WeatherCourse after = course;
    after.from   = course.to;
    after.to     = course.from;
    after.start  = 180.0;
    after.ground = ground(180.0);
    const WeatherData dry = WeatherData::on(after, 480.0);
    CHECK(!WeatherData::on(after, 181.0).ground.isBare());
    CHECK(!dry.falls());
    CHECK(dry.ground.wet < 0.1f);
    CHECK(dry.ground.pools > dry.ground.wet);
    CHECK(WeatherData::on(after, 180.0 + 1800.0).ground.isBare());
    // As they were asked for bit by bit, as every frame does.
    WeatherCourse later = after;
    later.start  = 300.0;
    later.from   = after.to;
    later.ground = WeatherData::on(after, 300.0).ground;
    CHECK_NEAR(WeatherData::on(later, 480.0).ground.pools, dry.ground.pools, 1e-3f);
}

TEST("snow comes from clouds, whitens the ground over a minute or two and melts over some, sooner in the rain") {
    WeatherSettings bare, snowy, rainy;
    snowy.snow = 1.0f;
    rainy.rain = 1.0f;
    const auto whiteAfter = [](const WeatherSettings& weather, float from, double seconds) {
        return WeatherData::on({weather, weather, 0.0, glm::dvec2(0.0), {0.0f, 0.0f, from}}, seconds).ground.snow;
    };
    CHECK(WeatherData::on({snowy, snowy, 0.0, glm::dvec2(0.0), {}}, 0.0).clouds.cover == 1.0f);
    CHECK(whiteAfter(snowy, 0.0f, 10.0) < 0.3f);
    CHECK(whiteAfter(snowy, 0.0f, 180.0) > 0.9f);
    CHECK(whiteAfter(bare, 1.0f, 60.0) > 0.5f);
    CHECK(whiteAfter(bare, 1.0f, 900.0) < 0.05f);
    CHECK(whiteAfter(rainy, 1.0f, 60.0) < 0.5f * whiteAfter(bare, 1.0f, 60.0));
    // It whitens the ground before it lies deep, and lies as deep as it was asked to whether or not more falls.
    WeatherSettings deep;
    deep.snowDepth = 0.4f;
    const auto lies = [](const WeatherSettings& weather, const WeatherGround& from, double seconds) {
        return WeatherData::on({weather, weather, 0.0, glm::dvec2(0.0), from}, seconds).ground;
    };
    CHECK(lies(deep, {}, 45.0).deep < 0.9f * deep.snowDepth * lies(deep, {}, 45.0).snow);
    CHECK_NEAR(lies(deep, {}, 1800.0).deep, deep.snowDepth, 1e-3f);
    CHECK(lies(deep, {}, 1800.0).snow == 1.0f);
    const WeatherGround drifts = lies(deep, {}, 1800.0);
    CHECK(lies(bare, drifts, 60.0).deep > 0.5f * deep.snowDepth);
    CHECK(lies(rainy, drifts, 60.0).deep < 0.5f * lies(bare, drifts, 60.0).deep);
    CHECK(lies(bare, drifts, 3600.0).isBare());
    // A little snow leaves patches, however long it lasts.
    WeatherSettings light = snowy;
    light.snow = 0.2f;
    CHECK(whiteAfter(light, 0.0f, 3600.0) < 0.5f);
    // So does a centimeter that lies, and two cover the ground.
    WeatherSettings thin;
    thin.snowDepth = 0.01f;
    CHECK_NEAR(WeatherGround::under(thin).snow, 0.5f, 0.01f);
    thin.snowDepth = 0.02f;
    CHECK(WeatherGround::under(thin).snow == 1.0f);
}

TEST("still water freezes over within minutes and thaws over some, and leaves the ground bare") {
    WeatherSettings mild, cold;
    cold.ice = 1.0f;
    const auto iceAfter = [](const WeatherSettings& weather, float from, double seconds) {
        return WeatherData::on({weather, weather, 0.0, glm::dvec2(0.0), {0.0f, 0.0f, 0.0f, 0.0f, from}}, seconds).ground;
    };
    CHECK(iceAfter(cold, 0.0f, 10.0).ice < 0.2f);
    CHECK(iceAfter(cold, 0.0f, 600.0).ice > 0.95f);
    CHECK(iceAfter(mild, 1.0f, 60.0).ice > 0.5f);
    CHECK(iceAfter(mild, 1.0f, 3600.0).ice == 0.0f);
    CHECK(iceAfter(cold, 0.0f, 600.0).isBare());
    WeatherSettings snowy;
    snowy.set(WeatherPreset::Blizzard);
    CHECK(WeatherGround::under(snowy).ice == 1.0f);
}

TEST("a fog that comes or goes keeps its shape and its color, and one that becomes another glides to its own") {
    WeatherSettings clear, low;
    low.fog        = 0.4f;
    low.fogHeight  = 2.0f;
    low.fogFalloff = 3.0f;
    low.fogIndoors = 1.0f;
    low.fogColor   = {0.6f, 0.5f, 0.4f};
    for (const WeatherSettings& halfway : {WeatherSettings::mix(clear, low, 0.5f), WeatherSettings::mix(low, clear, 0.5f)}) {
        WeatherSettings thinner = low;
        thinner.fog = 0.2f;
        CHECK(halfway == thinner);
    }
    WeatherSettings high = low;
    high.fogHeight  = 10.0f;
    high.fogFalloff = 100.0f;
    high.fogIndoors = 0.0f;
    high.fogColor   = {1.0f, 1.0f, 1.0f};
    const WeatherSettings between = WeatherSettings::mix(low, high, 0.25f);
    CHECK_NEAR(between.fogHeight, 4.0f, 1e-5f);
    CHECK_NEAR(between.fogFalloff, 27.25f, 1e-4f);
    CHECK_NEAR(between.fogIndoors, 0.75f, 1e-5f);
    CHECK_NEAR(between.fogColor.y, 0.625f, 1e-5f);
}

TEST("a thick fog closes the sky and a layer low over the ground does not, and only one that a roof keeps out asks where roofs are") {
    WeatherSettings fog;
    const auto weather = [&fog] { return WeatherData::on({fog, fog, 0.0, glm::dvec2(0.0), {}}, 0.0); };
    fog.fog = 0.7f;
    CHECK(weather().clouds.cover == 1.0f);
    CHECK(weather().meetsGround());
    fog.fogIndoors = 1.0f;
    CHECK(!weather().meetsGround());
    fog.fogFalloff = 1.0f;
    CHECK(weather().clouds.cover == 0.0f);
}

TEST("the air of a clear day hides nothing, and a thicker fog, harder rain and snow, and a gale in either hide more, and a gale whirls up a fog") {
    const auto hazeIn = [](const WeatherSettings& weather) {
        return WeatherData::on({weather, weather, 0.0, glm::dvec2(0.0), {}}, 0.0).haze();
    };
    const auto sightIn = [&](const WeatherSettings& weather) {
        const WeatherData::Haze haze = hazeIn(weather);
        return 3.912f / std::max(haze.falling + haze.fog, 1e-6f);
    };
    CHECK(!WeatherData{}.haze().any());
    WeatherSettings fog, rain, snow;
    float last = 1e6f;
    for (const float thick : {0.2f, 0.5f, 1.0f}) {
        fog.fog = thick;
        CHECK(sightIn(fog) < 0.5f * last);
        last = sightIn(fog);
    }
    rain.rain = snow.snow = 1.0f;
    CHECK(sightIn(rain) > 200.0f);
    CHECK(sightIn(snow) < sightIn(rain));
    WeatherSettings hurricane = rain, blizzard = snow;
    hurricane.windSpeed = blizzard.windSpeed = 30.0f;
    CHECK(sightIn(hurricane) < 100.0f);
    CHECK(sightIn(blizzard) < 25.0f);

    CHECK(hazeIn(fog).dust == 0.0f);
    CHECK(hazeIn(hurricane).dust == 0.0f);
    fog.windSpeed = 30.0f;
    CHECK(hazeIn(fog).dust > hazeIn(fog).fog);
}

TEST("a gust adds and a lull takes no more than the gusts' share, and the pattern moves with the air") {
    Wind wind;
    wind.velocity = {3.0f, -8.0f};
    wind.gusts    = 0.5f;
    Wind later = wind;
    later.travel = {4000.0, -1500.0};

    const float speed = glm::length(wind.velocity);
    float least = speed, most = speed, apart = 0.0f;
    for (int i = 0; i < 4000; ++i) {
        const glm::vec2 point(static_cast<float>(i % 63) * 1.7f, static_cast<float>(i / 63) * 1.9f);
        const glm::vec2 here = wind.at(point);
        least = std::min(least, glm::length(here));
        most  = std::max(most, glm::length(here));
        apart = std::max(apart, glm::distance(here, later.at(point + glm::vec2(later.travel))));
    }
    CHECK(least >= 0.5f * speed);
    CHECK(most <= 1.5f * speed);
    CHECK(most - least > 0.7f * speed);
    CHECK(apart < 0.02f);
}

TEST("lightning strikes by the clock alone, more often in a heavier storm, and never flashes more than three times in a second") {
    constexpr int A_SECOND = 200;
    constexpr double AN_HOUR = 3600.0;
    int strikes = 0, fewer = 0, falls = 0;
    std::vector<double> flashes;  // When each stroke came.
    float last = 0.0f;
    double farthest = 0.0;
    int64_t seen = -1, seenLess = -1;
    for (int i = 0; i < static_cast<int>(AN_HOUR) * A_SECOND; ++i) {
        const double seconds  = static_cast<double>(i) / A_SECOND;
        const Lightning storm = Lightning::at(1.0f, seconds);
        const Lightning less  = Lightning::at(0.3f, seconds);
        if (storm.strike.stretch != seen && storm.glow > 0.0f) {
            ++strikes;
            falls += storm.strike.falls;
            farthest = std::max(farthest, static_cast<double>(glm::length(storm.strike.from({50000.0, -9000.0}))));
        }
        fewer += less.strike.stretch != seenLess && less.glow > 0.0f;
        if (storm.glow > last) flashes.push_back(seconds);
        if (storm.glow > 0.0f) seen = storm.strike.stretch;
        if (less.glow > 0.0f) seenLess = less.strike.stretch;
        last = storm.glow;
    }
    const double most = AN_HOUR / Lightning::APART * static_cast<double>(Lightning::MOST);
    std::printf("  %d strikes in an hour, %d in a lighter storm, %d of them fall, the farthest %.0f m off\n", strikes, fewer, falls, farthest);
    CHECK_NEAR(static_cast<double>(strikes), most, 0.1 * most);
    CHECK_NEAR(static_cast<double>(fewer), 0.3 * most, 0.1 * most);
    CHECK_NEAR(static_cast<double>(falls), 0.5 * strikes, 0.1 * strikes);
    CHECK(farthest <= std::sqrt(0.5) * Lightning::TILE);
    size_t crowded = 0;
    for (size_t i = 3; i < flashes.size(); ++i) crowded += flashes[i] - flashes[i - 3] <= 1.0;
    CHECK(flashes.size() > static_cast<size_t>(strikes));
    CHECK(crowded == 0u);
    CHECK(Lightning::at(0.0f, 100.0).strike.stretch == -1);
    // The first one is over by then, so a storm that comes up now does not tell of it.
    CHECK(Lightning::at(1.0f, 2.0).strike.stretch == -1);
}

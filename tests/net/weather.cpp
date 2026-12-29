// The weather of a network game: the server's, at every end.

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_network/bit_stream.h"
#include "vkm_network/link.h"

#include "base/event/event_bus.h"
#include "core/frame/weather/weather_data.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/weather_course.h"
#include "net/message_bodies.h"
#include "system/weather/weather_events.h"

#include "harness/check.h"
#include "harness/match.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr int A_SECOND = TICK_RATE;

WeatherSettings storm() {
    WeatherSettings weather;
    weather.rain          = 0.8f;
    weather.windSpeed     = 10.0f;
    weather.lightning     = 0.5f;
    weather.changeSeconds = 6.0f;
    return weather;
}

} // namespace

TEST("the server decides the weather: each player has the same on its way, one who joins later too, and what a client asks for changes nothing") {
    Match match;
    double begun = 0.0;
    match.playTwo(6 * A_SECOND, [&](int frame) {
        if (frame == A_SECOND) {
            match.server.scene().environment().weather = storm();
            begun = match.server.clock().simTime();
        }
        if (frame > 2 * A_SECOND) match.client.scene().environment().weather.rain = 0.1f;
        if (frame < 6 * A_SECOND) return;
        const auto courseOf = [](Game& end) { return end.scene().state<WeatherForecast>().course.value(); };
        const WeatherCourse server = courseOf(match.server);
        CHECK(server.start >= begun);
        for (Game* end : {&match.client, &match.second}) {
            const WeatherCourse told = courseOf(*end);
            CHECK(told.to == storm());
            CHECK(told.start == server.start);
            const WeatherData there = WeatherData::on(server, server.start + 5.0);
            const WeatherData here  = WeatherData::on(told, server.start + 5.0);
            CHECK(here.now == there.now);
            CHECK(here.wind.travel == there.wind.travel);
            CHECK(here.clouds.travel == there.clouds.travel);
            CHECK(here.ground.wet == there.ground.wet);
            CHECK(end->scene().state<WeatherData>().now.rain > 0.2f);
        }
    }, 3 * A_SECOND);
}

TEST("a player hears once that the server's weather changes, and one who joins after that hears nothing of it") {
    Match match;
    match.server.clock().requestStep(20 * A_SECOND);
    WeatherSettings sudden = storm();
    sudden.changeSeconds = 0.5f;
    int heard = 0, heardLater = 0;
    match.client.events().subscribe<WeatherChangeEvent>([&](const WeatherChangeEvent&) { ++heard; });
    match.second.events().subscribe<WeatherChangeEvent>([&](const WeatherChangeEvent&) { ++heardLater; });
    match.playTwo(5 * A_SECOND, [&](int frame) {
        if (frame == A_SECOND) match.server.scene().environment().weather = sudden;
    }, 4 * A_SECOND);
    CHECK(match.second.scene().state<WeatherForecast>().course.value().to == sudden);
    CHECK(heard == 1);
    CHECK(heardLater == 0);
}

TEST("a change of the weather reaches a player whose packets get lost, and is not said again once it has") {
    constexpr size_t LOSES_FROM = 40, LOSES_TO = 60;
    constexpr size_t A_COURSE   = 100;  // It takes more bytes than this.
    Match match;
    size_t lost = 0, last = 0;
    Relay relay(match.port, [&](size_t index, bool up, std::vector<uint8_t>& bytes) {
        if (up) return true;
        last = bytes.size();
        const bool loses = index >= LOSES_FROM && index < LOSES_TO;
        lost += loses && last > A_COURSE;
        return !loses;
    });
    match.play(3 * A_SECOND, [&](int frame) {
        // Behind the first packets that get lost.
        if (frame == static_cast<int>(LOSES_FROM) + 10) match.server.scene().environment().weather = storm();
        if (frame < 3 * A_SECOND) return;
        CHECK(match.client.scene().state<WeatherForecast>().course.value().to == storm());
        CHECK(lost > 0u);
        CHECK(last < A_COURSE);
    }, &relay);
}

TEST("the weather goes on as it was for a player who leaves a server that has run longer") {
    Match match;
    match.server.clock().requestStep(20 * A_SECOND);
    // The clouds are closed already, so that it rains from the change's first second on.
    match.server.scene().environment().weather.clouds = 1.0f;
    std::vector<WeatherData> seen;
    match.play(5 * A_SECOND, [&](int frame) {
        if (frame == A_SECOND) match.server.scene().environment().weather = storm();
        if (frame == 4 * A_SECOND) match.clientNet().close();
        if (frame >= 3 * A_SECOND) seen.push_back(match.client.scene().state<WeatherData>());
    });
    CHECK(match.clientNet().isOffline());
    for (size_t i = 1; i < seen.size(); ++i) {
        // It goes on to the storm in steps, the largest as the player leaves.
        const float  harder = seen[i].now.rain - seen[i - 1].now.rain;
        const double moved  = glm::length(seen[i].clouds.travel - seen[i - 1].clouds.travel);
        CHECK(harder >= 0.0f);
        CHECK(harder < 0.05f);
        CHECK(moved < 10.0);
    }
    CHECK(seen.back().now.rain > seen.front().now.rain + 0.2f);
}

TEST("a snapshot whose weather holds a number that is not finite does not decode, and one past its range is the nearest in it") {
    const auto decodes = [](float rain, double start) {
        SnapshotHeader said;
        said.weather.emplace().to.rain = rain;
        said.weather->start = start;
        std::vector<uint8_t> bytes;
        Vkm::Network::BitWriter out(bytes, Vkm::Network::MAX_PAYLOAD);
        said.write(out);
        Vkm::Network::BitReader in(bytes.data(), bytes.size());
        SnapshotHeader read;
        const bool sound = read.read(in) && !in.failed();
        if (sound) CHECK(read.weather->to.rain <= 1.0f);
        return sound;
    };
    CHECK(decodes(0.5f, 8.0));
    CHECK(decodes(1e30f, 8.0));
    CHECK(!decodes(std::numeric_limits<float>::quiet_NaN(), 8.0));
    CHECK(!decodes(0.5f, std::numeric_limits<double>::infinity()));
}

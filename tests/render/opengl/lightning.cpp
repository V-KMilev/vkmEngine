// A strike of lightning in the picture: its light on what lies open to the sky, and its bolt.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <optional>

#include <glm/glm.hpp>

#include "core/clock.h"
#include "core/frame/weather/lightning.h"
#include "core/frame/weather/weather_data.h"
#include "ecs/component/render/mesh.h"
#include "ecs/settings/environment.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr float  NEAR_ENOUGH = 2500.0f;  // How far a strike may be to be looked at, in meters.
constexpr double TICK        = 1.0 / 60.0;

// The heaviest storm's first bolt near the origin.
Lightning::Strike firstBolt() {
    for (double seconds = 0.0;; seconds += Lightning::LASTS) {
        const Lightning::Strike strike = Lightning::at(1.0f, seconds).strike;
        if (strike.stretch >= 0 && strike.falls && glm::length(strike.from(glm::dvec2(0.0))) < NEAR_ENOUGH) return strike;
    }
}

} // namespace

TEST("a strike of lightning lights what lies open for a moment, and its bolt stands where it strikes") {
    const Lightning::Strike bolt = firstBolt();
    const glm::vec2 way = glm::normalize(bolt.from(glm::dvec2(0.0)));
    const glm::vec3 ahead(way.x, 0.0f, way.y);
    const glm::vec3 aside(-way.y, 0.0f, way.x);

    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    const MaterialHandle white = material(screen.resources(), "test:white", glm::vec3(0.5f), 0.8f);
    const auto roof = [&](const glm::vec3& at, float across) {
        scene.get<Mesh>(place(scene, shapes.cube, white, at + glm::vec3(0.0f, 0.1f, 0.0f), {across, 0.2f, across})).movable = false;
    };
    scene.get<Mesh>(addFloor(scene, shapes, white)).movable = false;
    const glm::vec3 open = 6.0f * aside, roofed = -6.0f * aside, ceiling = 6.0f * ahead + 10.0f * aside + glm::vec3(0.0f, 6.0f, 0.0f);
    roof(roofed + glm::vec3(0.0f, 1.2f, 0.0f), 10.0f);
    roof(ceiling, 6.0f);
    Environment& env = scene.environment();
    env.weather.clouds        = 1.0f;
    env.weather.lightning     = 1.0f;
    env.weather.changeSeconds = 0.0f;
    const EntityId eye = addEye(scene, -9.0f * ahead + glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 3.5f, 0.0f));

    std::optional<Picture> before, during;
    screen.play(static_cast<int>((bolt.start + Lightning::LASTS) / TICK), [&](int) {
        const Lightning& now = scene.state<WeatherData>().lightning;
        if (now.strike.start == bolt.start && now.glow > 0.0f) {
            during = screen.picture();
            screen.finish();
        } else if (!before && now.glow == 0.0f && bolt.start - screen.game().clock().simTime() < 4.0 * TICK) {
            before = screen.picture();
        }
    });
    REQUIRE(before.has_value());
    REQUIRE(during.has_value());

    // By which share of itself the picture at a place gets brighter.
    const auto flares = [&](const glm::vec3& place) {
        const Rect rect = Rect::around(pixelOf(scene, eye, place), 3);
        return luminance(during->mean(rect)) / luminance(before->mean(rect)) - 1.0f;
    };
    // The sky over the middle of the horizon, and beside it.
    const glm::vec2 horizon = pixelOf(scene, eye, 1000.0f * ahead + glm::vec3(0.0f, 60.0f, 0.0f));
    const auto brightest = [&](float right) {
        float most = 0.0f;
        for (int x = -12; x <= 12; ++x) most = std::max(most, luminance(during->at(static_cast<uint32_t>(horizon.x + right) + x, static_cast<uint32_t>(horizon.y))));
        return most;
    };
    std::printf("  %.0f m off after %.1f s: brighter by %.2f in the open, %.2f under a roof and %.2f on a ceiling; the sky is %.0f at the bolt and %.0f beside it\n", glm::length(bolt.from(glm::dvec2(0.0))), bolt.start, flares(open), flares(roofed), flares(ceiling), brightest(0.0f), brightest(60.0f));
    // A tenth more is seen at once. What the open sky does not see gets the strike's light by way of the air and of other things alone.
    CHECK(flares(open) > 0.1f);
    CHECK(flares(roofed) < 0.5f * flares(open));
    CHECK(flares(ceiling) < 0.5f * flares(open));
    CHECK(brightest(0.0f) > brightest(60.0f) + 20.0f);
}

TEST("a bolt a kilometer off stands out in a storm at night, and is lost in a fog that hides the sun") {
    const Lightning::Strike bolt = firstBolt();
    const glm::vec2 place = bolt.from(glm::dvec2(0.0));
    const glm::vec2 way   = glm::normalize(place);
    const glm::vec3 ahead(way.x, 0.0f, way.y);
    const glm::vec3 from = glm::vec3(place.x, 2.0f, place.y) - 1000.0f * ahead;

    // By how much the brightest of the sky where the bolt stands outshines the sky beside it, on average over some rows of the picture.
    const auto standsOut = [&](WeatherSettings weather) {
        weather.lightning     = 1.0f;
        weather.changeSeconds = 0.0f;
        Screen screen;
        Scene& scene = screen.scene();
        scene.environment().weather          = weather;
        scene.environment().sky.sunElevation = -30.0f;
        const EntityId eye = addEye(scene, from, from + 100.0f * ahead + glm::vec3(0.0f, 10.0f, 0.0f));

        // As the strike begins, the whole air is as white as the bolt.
        std::optional<Picture> during;
        screen.play(static_cast<int>((bolt.start + Lightning::LASTS) / TICK), [&](int) {
            const Lightning& now = scene.state<WeatherData>().lightning;
            if (now.strike.start != bolt.start || now.glow <= 0.0f || now.glow > 0.3f) return;
            during = screen.picture();
            screen.finish();
        });
        REQUIRE(during.has_value());

        // High up, where the fog about the bolt is thin and the fog on the way there is not.
        constexpr uint32_t ROWS = 20;
        const glm::uvec2 high = pixelOf(scene, eye, from + 1000.0f * ahead + glm::vec3(0.0f, 500.0f, 0.0f));
        float brightest = 0.0f;
        for (uint32_t y = high.y - ROWS; y < high.y; ++y) {
            float most = 0.0f;
            for (uint32_t x = high.x - 30; x <= high.x + 30; ++x) most = std::max(most, luminance(during->at(x, y)));
            brightest += most / ROWS;
        }
        return brightest - luminance(during->mean({high.x + 60, high.y - ROWS, high.x + 90, high.y}));
    };

    WeatherSettings storm, fog;
    storm.set(WeatherPreset::Storm);
    fog.clouds = 1.0f;
    fog.fog    = 0.6f;
    const float seen = standsOut(storm), lost = standsOut(fog);
    std::printf("  the bolt outshines the sky beside it by %.0f in the storm and by %.0f in the fog\n", seen, lost);
    CHECK(seen > 40.0f);
    CHECK(lost < 5.0f);
}

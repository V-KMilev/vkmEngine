// What falls out of the clouds in the picture: how much of the rain one sees, where it lands, what drips, and the flakes before a lamp.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

#include <glm/glm.hpp>

#include "core/frame/weather/wind.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/render/mesh.h"
#include "ecs/settings/environment.h"
#include "io/asset/engine_assets.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// A dark world under a closed cover, whose weather is there at once.
struct Weathered {
    Screen           screen;
    Scene&           scene   = screen.scene();
    Shapes           shapes{screen.resources()};
    MaterialHandle   dark    = material(screen.resources(), "test:dark", glm::vec3(0.05f), 0.9f);
    WeatherSettings& weather = scene.environment().weather;

    Weathered() {
        weather.clouds        = 1.0f;
        weather.gusts         = 0.0f;
        weather.changeSeconds = 0.0f;
    }

    // A slab whose top is at @p top.
    void lay(const glm::vec3& top, const glm::vec2& across, float thick) {
        place(scene, shapes.cube, dark, top - glm::vec3(0.0f, 0.5f * thick, 0.0f), {across.x, thick, across.y});
    }
};

struct Specks {
    float bright = 0.0f;
    float dark   = 0.0f;
};

// The shares of @p rect that are over @p levels brighter, or darker, than what lies two pixels off to both sides, or above and below.
Specks specksOn(const Picture& frame, const Rect& rect, float levels) {
    constexpr uint32_t APART = 2;
    Specks specks;
    for (uint32_t y = rect.y0; y < rect.y1; ++y) {
        for (uint32_t x = rect.x0; x < rect.x1; ++x) {
            const float here  = luminance(frame.at(x, y));
            const auto across = std::minmax({luminance(frame.at(x - APART, y)), luminance(frame.at(x + APART, y))});
            const auto along  = std::minmax({luminance(frame.at(x, y - APART)), luminance(frame.at(x, y + APART))});
            specks.bright += here > std::min(across.second, along.second) + levels;
            specks.dark   += here < std::max(across.first, along.first) - levels;
        }
    }
    const float pixels = static_cast<float>((rect.x1 - rect.x0) * (rect.y1 - rect.y0));
    return {specks.bright / pixels, specks.dark / pixels};
}

struct Fall {
    double flash = 0.0;
    double rows  = 0.0;
};

// Of the light that comes and goes over @p frames: how much of it the brightest frame has, over the mean one, and by how much it grows more like itself again further down the picture, as only even rows do.
Fall fallIn(const std::vector<Picture>& frames) {
    std::vector<float> dark(WIDTH * HEIGHT, 255.0f);
    const auto lightAt = [](const Picture& frame, size_t pixel) {
        return luminance(frame.at(static_cast<uint32_t>(pixel % WIDTH), static_cast<uint32_t>(pixel / WIDTH)));
    };
    for (const Picture& frame : frames) {
        for (size_t i = 0; i < dark.size(); ++i) dark[i] = std::min(dark[i], lightAt(frame, i));
    }

    std::array<double, 21> alike = {};  // By how many pixels further down.
    double brightest = 0.0;
    double all       = 0.0;
    for (const Picture& frame : frames) {
        std::vector<double> falling(dark.size());
        double light = 0.0;
        for (size_t i = 0; i < dark.size(); ++i) {
            falling[i] = lightAt(frame, i) - dark[i];
            light     += falling[i];
        }
        brightest = std::max(brightest, light);
        all      += light;
        for (size_t down = 0; down < alike.size(); ++down) {
            for (size_t i = down * WIDTH; i < falling.size(); ++i) alike[down] += falling[i] * falling[i - down * WIDTH];
        }
    }

    double rows  = 0.0;
    double least = alike[0];
    for (const double here : alike) {
        rows  = std::max(rows, here - least);
        least = std::min(least, here);
    }
    return {brightest * static_cast<double>(frames.size()) / all, rows / alike[0]};
}

} // namespace

TEST("the harder it rains the more of it one sees, from the few fine streaks of a drizzle on") {
    Weathered world;
    // Seven meters off, where the haze of a downpour does not hide its streaks.
    place(world.scene, world.shapes.cube, world.dark, {0.0f, 3.0f, 1.0f}, {80.0f, 60.0f, 0.2f});
    addEye(world.scene, {0.0f, 3.0f, 8.0f}, {0.0f, 3.0f, 0.0f});
    const auto rain = [&](float hard) { return [&weather = world.weather, hard] { weather.rain = hard; }; };
    const auto wait = [] {};
    const std::vector<Picture> frames = world.screen.shots({rain(0.1f), wait, rain(0.5f), wait, rain(1.0f), wait});
    REQUIRE(frames.size() == 7u);
    const float drizzle  = differing(frames[1], frames[2]);
    const float shower   = differing(frames[3], frames[4]);
    const float downpour = differing(frames[5], frames[6]);
    std::printf("  it moves in %.4f of the picture in a drizzle, in %.4f in a shower and in %.4f in a downpour\n", drizzle, shower, downpour);
    CHECK(drizzle > 0.002f);
    CHECK(drizzle < 0.13f * downpour);
    CHECK(downpour > shower);
}

TEST("rain splashes on still water as it does on the ground") {
    Weathered world;
    // The ground on the left and a pond on the right, as high as one another. The pond casts no shadow, so the map from above does not know it.
    constexpr float HIGH = 0.5f;
    world.lay({0.0f, 0.0f, 0.0f}, {40.0f, 40.0f}, 1.0f);
    world.lay({-4.0f, HIGH, 0.0f}, {8.0f, 8.0f}, HIGH);
    const MeshHandle surface = world.screen.resources().add(engineShape(EngineShapes::PLANE), "test:plane");
    const EntityId pond = place(world.scene, surface, world.dark, {4.0f, HIGH, 0.0f}, {8.0f, 1.0f, 8.0f});
    world.scene.get<Mesh>(pond).castShadows = false;
    Water still;
    still.ripples = 0.0f;
    still.depth   = HIGH;
    world.scene.add(pond, still);
    // Low over them, so that few drops are in the air before them.
    addEye(world.scene, {0.0f, 1.5f, 1.2f}, {0.0f, HIGH, 0.0f});
    world.weather.rain = 1.0f;
    const auto wait = [] {};
    float ground    = 0.0f;
    float water     = 0.0f;
    for (const Picture& frame : world.screen.shots({wait, wait})) {
        constexpr uint32_t EDGE = 8, TOP = HEIGHT / 2;
        ground += specksOn(frame, {EDGE, TOP, WIDTH / 2 - EDGE, HEIGHT - EDGE}, 20.0f).bright;
        water  += specksOn(frame, {WIDTH / 2 + EDGE, TOP, WIDTH - EDGE, HEIGHT - EDGE}, 20.0f).bright;
    }
    std::printf("  splashes on %.4f of the ground and on %.4f of the water, in three frames\n", ground, water);
    CHECK(ground > 0.005f);
    CHECK(water > 0.6f * ground);
}

TEST("water drips off the edge of a roof while it is wet, and nowhere else once the rain is over, and a gale tears it off before it drips") {
    Weathered world;
    world.lay({0.0f, 0.0f, 0.0f}, {40.0f, 40.0f}, 1.0f);
    // Its front edge is at 0 along Z, on the left half of the picture.
    world.lay({-4.0f, 3.0f, -3.0f}, {7.0f, 6.0f}, 0.2f);
    const EntityId eye = addEye(world.scene, {0.0f, 1.7f, 6.0f}, {0.0f, 1.7f, 0.0f});
    world.weather.rain = 1.0f;
    std::vector<Picture> frames;
    world.screen.play(32, [&](int frame) {
        // In play, as a frozen world would be as dry at once as the new weather leaves it.
        if (frame == 1) world.weather.rain = 0.0f;
        if (frame >= 20 && frame % 4 == 0) frames.push_back(world.screen.picture());
        if (frame == 24) world.weather.windSpeed = Wind::HARDEST;
    });
    REQUIRE(frames.size() == 4u);
    // From under the edge down to the ground there, and the same place in the open.
    const auto below = [&](float x) {
        const Rect high = Rect::around(pixelOf(world.scene, eye, {x - 2.0f, 2.7f, 0.0f}), 1);
        const Rect low  = Rect::around(pixelOf(world.scene, eye, {x + 2.0f, 0.2f, 0.0f}), 1);
        return Rect{high.x0, high.y0, low.x1, low.y1};
    };
    // Ground that dries in the wind grows lighter by less than that in so few frames.
    const float edge  = differing(frames[0], frames[1], SAME_LEVELS, below(-3.0f));
    const float open  = differing(frames[0], frames[1], SAME_LEVELS, below(3.0f));
    const float blown = differing(frames[2], frames[3], SAME_LEVELS, below(-3.0f));
    std::printf("  drips on %.4f of the picture under the edge, on %.4f in the open and on %.4f under the edge in a gale\n", edge, open, blown);
    CHECK(edge > 0.001f);
    CHECK(open == 0.0f);
    CHECK(blown < 0.1f * edge);
}

TEST("no flake that a lamp hardly lights is a dark speck before its glow") {
    Weathered world;
    world.lay({0.0f, 0.0f, 0.0f}, {80.0f, 80.0f}, 1.0f);
    place(world.scene, world.shapes.cube, world.dark, {0.0f, 10.0f, -8.0f}, {60.0f, 20.0f, 0.2f});
    addLamp(world.scene, {0.0f, 2.5f, -3.0f}, {1.0f, 0.72f, 0.42f}, 6.0f, 10.0f);
    const EntityId eye = addEye(world.scene, {0.0f, 2.0f, 9.0f}, {0.0f, 2.5f, 0.0f});
    world.scene.environment().sky.sunElevation = -25.0f;
    world.weather.windSpeed = 25.0f;
    const std::vector<Picture> frames = world.screen.shots({[&] { world.weather.snow = 1.0f; }});
    REQUIRE(frames.size() == 2u);
    const Specks specks = specksOn(frames[1], Rect::around(pixelOf(world.scene, eye, {0.0f, 2.5f, -3.0f}), 24), 4.0f);
    std::printf("  round the lamp %.4f of the picture is brighter than what lies beside it, and %.4f darker\n", specks.bright, specks.dark);
    CHECK(specks.bright > 0.003f);
    CHECK(specks.dark < 0.003f);
}

TEST("the rain before a lamp falls in no even rows, and none of its far sheets lights up whole") {
    Weathered world;
    const glm::vec3 lamp = {0.0f, 20.0f, 0.0f};
    addLamp(world.scene, lamp, glm::vec3(1.0f), 20.0f, 1.5f);
    // From where the sheets stand before the lamp and beside it, through a narrow lens.
    const EntityId eye = addEye(world.scene, {0.0f, 20.0f, 14.0f}, lamp);
    world.scene.get<Camera>(eye).fovY = 0.3f;
    world.scene.environment().sky.sunElevation = -25.0f;
    world.weather.rain = 1.0f;
    std::vector<Picture> frames;
    world.screen.play(UNDER_WAY + 80, [&](int frame) { if (frame > UNDER_WAY) frames.push_back(world.screen.picture()); }, 5);
    const Fall fall = fallIn(frames);
    std::printf("  the brightest of %zu frames has %.2f times the light of the mean one, and its rows stand out by %.3f\n", frames.size(), fall.flash, fall.rows);
    CHECK(fall.flash < 2.0);
    CHECK(fall.rows < 0.045);
}

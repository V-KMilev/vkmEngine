// The drawn water: whole, where gameplay finds it, and rippled as its spectrum says.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "vkm_opengl/shader/compute_shader.h"

#include "frame/water/gl_water.h"
#include "ecs/component/landscape/water.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/wave_settings.h"
#include "ecs/settings/weather_settings.h"
#include "core/frame/water/wave_frame.h"
#include "io/asset/engine_assets.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("water that takes the waves is drawn whole and with them, however coarse its mesh") {
    // The engine's plane, a meter across, stretched 30: its four corners alone would draw a flat sheet.
    Screen screen;
    Scene& scene = screen.scene();
    MaterialAsset optics;
    optics.albedo    = {0.1f, 0.3f, 0.35f, 1.0f};
    optics.roughness = 0.05f;
    optics.ior       = 1.33f;
    const EntityId sea = place(
        scene,
        screen.resources().add(engineShape(EngineShapes::PLANE), "test:plane"),
        screen.resources().add(std::move(optics), "test:water"),
        glm::vec3(0.0f),
        glm::vec3(30.0f, 1.0f, 30.0f)
    );
    Water water;
    water.waves   = 1.0f;
    water.ripples = 1.0f;
    water.depth   = 0.0f;
    scene.add(sea, water);
    scene.environment().waves.shape.windSpeed = 12.0f;
    addSun(scene);
    addEye(scene, {0.0f, 2.5f, 12.0f}, {0.0f, 0.0f, 0.0f});

    const std::vector<Picture> frames = screen.shots({
        // The waves alone: no ripples, so what shows is the surface the vertices make.
        [&] { scene.get<Water>(sea).ripples = 0.0f; },
        // The same sheet taking no waves, which draws its two triangles flat.
        [&] { scene.get<Water>(sea).waves = 0.0f; },
    });
    REQUIRE(frames.size() == 3u);

    // The water fills the frame's lower half; a pixel its color pass dropped stays black.
    constexpr uint32_t TOP = HEIGHT / 2 + 20;
    int lost = 0;
    for (uint32_t y = TOP; y < HEIGHT; ++y) {
        for (uint32_t x = 0; x < WIDTH; ++x) lost += luminance(frames[0].at(x, y)) < 6.0f;
    }
    CHECK(lost == 0);
    for (size_t i = 0; i < 2; ++i) CHECK(lit(frames[i]) > 0.95f);

    // The brightness spread along the rows of the frame's lower half. A flat sheet changes only down the frame, so waves show as spread along a row.
    const auto spread = [](const Picture& frame) {
        double squares = 0.0;
        int count = 0;
        for (uint32_t y = TOP; y < HEIGHT; ++y) {
            double sum = 0.0;
            for (uint32_t x = 0; x < WIDTH; ++x) sum += luminance(frame.at(x, y));
            const double mean = sum / WIDTH;
            for (uint32_t x = 0; x < WIDTH; ++x) {
                const double off = luminance(frame.at(x, y)) - mean;
                squares += off * off;
                ++count;
            }
        }
        return static_cast<float>(std::sqrt(squares / count));
    };
    const float waved = spread(frames[1]);
    const float flat  = spread(frames[2]);
    std::printf("  the sea's brightness spread along its rows, waved %.2f levels, flat %.2f\n", waved, flat);
    CHECK(waved > 1.6f * flat);
    CHECK(waved > 1.5f);
}

TEST("water drawn from its mesh and water laid on its own grid give the vertex stage the same inputs, so the driver builds water's programs once") {
    Screen screen;
    Scene& scene = screen.scene();
    const MeshHandle plane = screen.resources().add(engineShape(EngineShapes::PLANE), "test:plane");
    const MaterialHandle optics = screen.resources().add(MaterialAsset{}, "test:water");
    const glm::vec3 size(10.0f, 1.0f, 10.0f);
    // A pond taking no waves draws its mesh; a sea taking them, its grid.
    const EntityId pond = place(scene, plane, optics, glm::vec3(-8.0f, 0.0f, 0.0f), size);
    const EntityId sea  = place(scene, plane, optics, glm::vec3(8.0f, 0.0f, 0.0f), size);
    Water still;
    still.waves = 0.0f;
    still.depth = 0.0f;
    scene.add(pond, still);
    Water waved;
    waved.waves = 1.0f;
    waved.depth = 0.0f;
    scene.add(sea, waved);
    scene.environment().waves.shape.windSpeed = 12.0f;
    addSun(scene);
    addEye(scene, {0.0f, 6.0f, 18.0f}, {0.0f, 0.0f, 0.0f});

    const Rebuilds rebuilds;
    screen.shot();
    const std::vector<std::string> rebuilt = rebuilds.all();
    for (const std::string& label : rebuilt) std::printf("  built again: %s\n", label.c_str());
    CHECK(std::count(rebuilt.begin(), rebuilt.end(), "water") == 0);
}

TEST("still water foams round a wall that stands on its floor, whichever of the two is drawn first, and round a post sunk into it") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    // Things of one material are drawn in the order of their meshes.
    const MeshHandle first    = r.add(engineShape(EngineShapes::CUBE), "test:first");
    const MeshHandle second   = r.add(engineShape(EngineShapes::CUBE), "test:second");
    const MaterialHandle dark = material(r, "test:dark", {0.02f, 0.02f, 0.02f}, 0.9f);
    const auto pool = [&](float side, MeshHandle floor, MeshHandle wall) {
        place(scene, floor, dark, {side * 4.0f, -0.5f, 0.0f}, {8.0f, 1.0f, 8.0f});
        place(scene, wall, dark, {side * 5.5f, 0.75f, 0.0f}, {1.0f, 1.5f, 4.0f});
    };
    pool(-1.0f, first, second);
    pool(1.0f, second, first);
    // A post whose foot is under the floor.
    place(scene, first, dark, {0.0f, 0.0f, 0.0f}, {1.0f, 3.0f, 4.0f});
    const EntityId pond = place(
        scene,
        r.add(engineShape(EngineShapes::PLANE), "test:plane"),
        dark,
        {0.0f, 0.5f, 0.0f},
        {16.0f, 1.0f, 8.0f}
    );
    Water still;
    still.waves     = 0.0f;
    still.depth     = 0.5f;
    still.waterline = 0.0f;
    scene.add(pond, still);
    addSun(scene);
    addEye(scene, {0.0f, 9.0f, 0.1f}, {0.0f, 0.0f, 0.0f});

    const std::vector<Picture> frames = screen.shots({
        [&] { scene.get<Water>(pond).waterline = 1.0f; },
    });
    REQUIRE(frames.size() == 2u);
    // The pixels that the waterline whitens, in each third of the frame.
    uint32_t foams[3] = {0, 0, 0};
    for (uint32_t y = 0; y < HEIGHT; ++y) {
        for (uint32_t x = 0; x < WIDTH; ++x) {
            foams[3 * x / WIDTH] += luminance(frames[1].at(x, y)) > 2.0f * luminance(frames[0].at(x, y));
        }
    }
    std::printf("  foam round the wall on the left %u pixels, the post %u, the wall on the right %u\n", foams[0], foams[1], foams[2]);
    // Whole foam lies a third of its width deep round each: a ring of 13 meters by 30 cm, of a view some 18 meters wide.
    for (const uint32_t foam : foams) CHECK(foam > WIDTH * HEIGHT / 100);
}

TEST("the harder the weather's wind blows, the more of a sea is white, but nothing of a pond or of a sea that never foams") {
    Screen screen;
    Scene& scene = screen.scene();
    const MeshHandle plane = screen.resources().add(engineShape(EngineShapes::PLANE), "test:plane");
    const MaterialHandle dark = material(screen.resources(), "test:dark", {0.02f, 0.02f, 0.02f}, 0.9f);
    const auto pour = [&](float x, float waves, float foam) {
        Water water;
        water.waves   = waves;
        water.ripples = 1.0f;
        water.depth   = 0.0f;
        water.foam    = foam;
        scene.add(place(scene, plane, dark, {x, 0.0f, 0.0f}, {24.0f, 1.0f, 48.0f}), water);
    };
    // From above, each fills a third of the frame, in this order.
    constexpr uint32_t SEA = 0, POND = 1, NEVER_FOAMS = 2;
    pour(-25.0f, 1.0f, 0.2f);
    pour(0.0f, 0.0f, 0.2f);
    pour(25.0f, 1.0f, 0.0f);
    addSun(scene);
    addEye(scene, {0.0f, 30.0f, 0.1f}, {0.0f, 0.0f, 0.0f});
    WeatherSettings& weather = scene.environment().weather;
    weather.gusts         = 0.0f;
    weather.changeSeconds = 0.0f;

    const std::vector<Picture> frames = screen.shots({
        [&] { weather.windSpeed = 16.0f; },
        [&] { weather.windSpeed = 45.0f; },
    });
    REQUIRE(frames.size() == 3u);
    // The part of a third that is white: twice as bright as the pond in still air. Its edges are left out, as the waves carry them to and fro.
    const auto middleOf = [](uint32_t third) {
        constexpr uint32_t WIDE = WIDTH / 3, EDGE = 16;
        return Rect{third * WIDE + EDGE, 0, (third + 1) * WIDE - EDGE, HEIGHT};
    };
    const float bright = 2.0f * luminance(frames[0].mean(middleOf(POND)));
    const auto white = [&](const Picture& frame, uint32_t third) {
        const Rect rect = middleOf(third);
        uint32_t found  = 0;
        for (uint32_t y = rect.y0; y < rect.y1; ++y) {
            for (uint32_t x = rect.x0; x < rect.x1; ++x) found += luminance(frame.at(x, y)) > bright;
        }
        return static_cast<float>(found) / static_cast<float>((rect.x1 - rect.x0) * (rect.y1 - rect.y0));
    };
    const float still = white(frames[0], SEA), storm = white(frames[1], SEA), hurricane = white(frames[2], SEA);
    std::printf("  of the sea, %.3f is white in still air, %.3f in a storm, %.3f in a hurricane\n", still, storm, hurricane);
    CHECK(storm > still + 0.1f);
    CHECK(hurricane > storm + 0.3f);
    for (const Picture& frame : frames) {
        CHECK(white(frame, POND) < 0.001f);
        CHECK(white(frame, NEVER_FOAMS) < 0.001f);
    }
}

TEST("the GPU moves and turns the water where WaveSurface says, within a centimeter, at all and half of the waves") {
    // Gameplay floats things on WaveSurface's water and the GPU draws waves.glsl's: one sum stated twice.
    const Probes probes;
    WaveSettings storm;
    storm.shape.windSpeed  = 14.0f;
    storm.shape.choppiness = 1.0f;
    storm.calmCenter       = {5.0f, -5.0f};
    storm.calmRadius       = 30.0f;
    storm.stillRadius      = 90.0f;
    // Two surges over the points, one whole and one with its end among them.
    storm.surges[0] = {{-20.0f, 10.0f}, glm::normalize(glm::vec2(0.6f, 0.8f)), 1.4f, 1.5f, 12.0f};
    storm.surges[1] = {{40.0f, -30.0f}, {1.0f, 0.0f}, 0.8f, 1.0f, 20.0f};
    WaveSettings lake = storm;
    lake.shape.windSpeed = 0.0f;

    constexpr int POINTS = 256;
    std::vector<glm::vec4> rows(2 * POINTS, glm::vec4(0.0f));
    for (int i = 0; i < POINTS; ++i) {
        const float x = static_cast<float>(i) * 0.43f - 55.0f;
        const float z = std::fmod(static_cast<float>(i) * 7.9f, 120.0f) - 60.0f;
        rows[2 * i] = glm::vec4(x, z, 0.0f, 0.0f);
    }

    // The worst gap between the GPU's water and the CPU's: x the displacement, y the normal where it moved.
    GLWater water;
    const auto apart = [&](const WaveFrame& waves, float share) {
        water.upload(waves, false);
        water.drawSwell(waves);
        const auto shared = [&](Vkm::OpenGL::ComputeShader& probe) {
            probe.setUniform1f("u_share", share);
        };
        const std::vector<glm::vec4> read = probes.run("wave_surface", rows, shared);
        // A NaN the GPU gave is worst of all, where std::max would drop it.
        const auto worse = [](float most, float off) {
            return std::isnan(off) || off > most ? off : most;
        };
        glm::vec2 worst(0.0f);
        for (int i = 0; i < POINTS; ++i) {
            const glm::vec2 rest(rows[2 * i]);
            const glm::vec3 moved(read[2 * i]);
            const glm::vec3 normal(read[2 * i + 1]);
            const glm::vec2 over = rest + glm::vec2(moved.x, moved.z);
            worst.x = worse(worst.x, glm::length(moved - waves.surface.displacement(rest, share)));
            worst.y = worse(worst.y, glm::length(normal - waves.surface.normalAt(over, share)));
        }
        return worst;
    };

    WaveFrame sea;
    sea.surface = WaveSurface::at(storm, 1234.5);
    WaveFrame still;
    still.surface = WaveSurface::at(lake, 1234.5);
    const glm::vec2 whole = apart(sea, 1.0f);
    const glm::vec2 half  = apart(sea, 0.5f);
    const glm::vec2 calm  = apart(still, 1.0f);
    std::printf(
        "  waves %.2f m high: the GPU's water within %.4f m and %.4f of the CPU's, at half %.4f m and %.4f; "
        "windless, its surges within %.4f m\n",
        sea.surface.significantHeight(),
        whole.x,
        whole.y,
        half.x,
        half.y,
        calm.x
    );
    CHECK(sea.surface.significantHeight() > 1.0f);
    CHECK(whole.x < 0.01f);
    CHECK(whole.y < 0.01f);
    CHECK(half.x < 0.01f);
    CHECK(half.y < 0.01f);
    CHECK(!still.surface.swell);
    CHECK(calm.x < 0.01f);
}

TEST("the GPU draws the ripples from WaveSpectrum's density, in deep water and shallow") {
    // rippleDensity in ripples.glsl states WaveSpectrum::density again: the two agree at each wavenumber, with the wind and against it.
    const Probes probes;
    for (const float depth : {0.0f, 1.5f}) {
        WaveSettings settings;
        settings.shape.windSpeed     = 9.0f;
        settings.shape.windDirection = 40.0f;
        settings.shape.spread        = 0.4f;
        settings.shape.depth         = depth;
        settings.shape.heightScale   = 1.3f;
        WaveFrame waves;
        waves.surface = WaveSurface::at(settings, 3.0);
        waves.ripples = Ripples::at(settings, 3.0);
        GLWater water;
        water.upload(waves, true);

        // Sixteen wavenumbers across the band, in each of eight directions.
        constexpr int POINTS = 128;
        std::vector<glm::vec4> rows(POINTS);
        for (int i = 0; i < POINTS; ++i) {
            const float k     = waves.ripples.longest * std::pow(40.0f, static_cast<float>(i % 16) / 15.0f);
            const float angle = glm::two_pi<float>() * static_cast<float>(i / 16) / 8.0f + 0.3f;
            rows[i] = glm::vec4(k * std::cos(angle), k * std::sin(angle), 0.0f, 0.0f);
        }
        const std::vector<glm::vec4> read = probes.run("ripple_density", rows);

        float worst = 0.0f;
        for (int i = 0; i < POINTS; ++i) {
            const float cpu = waves.ripples.spectrum.density(glm::vec2(rows[i]));
            const float gpu = read[i].x;
            if (std::isnan(gpu)) worst = gpu;  // fails the check below, as std::max would not
            else if (cpu > 1e-12f) worst = std::max(worst, std::abs(gpu - cpu) / cpu);
            else if (gpu > 1e-12f) worst = 1.0f;
        }
        std::printf(
            "  %s water: the GPU's density within %.4f%% of the CPU's\n",
            depth > 0.0f ? "shallow" : "deep",
            100.0f * worst
        );
        CHECK(waves.ripples.any());
        CHECK(worst < 0.001f);
    }
}

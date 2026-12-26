// What the wind bends: where the GPU puts a plant's points, and the plant and its shadow in the picture.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

#include <glm/glm.hpp>

#include "core/frame/weather/weather_data.h"
#include "ecs/component/render/mesh.h"
#include "ecs/settings/environment.h"
#include "frame/gl_weather.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/material_asset.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("the GPU's wind is Wind::at's, and it moves no point of a plant out of the room that the cull gives it, a stiff or a soft plant, in a light wind or the hardest that can be asked for") {
    const Probes probes;
    constexpr int POINTS = 512;
    std::vector<glm::vec4> rows(POINTS);
    for (int i = 0; i < POINTS; ++i) {
        const float sway = 0.02f * static_cast<float>(1 + i % 7 * i % 50);
        rows[i] = {static_cast<float>(i % 8) - 3.5f, static_cast<float>(i / 8 % 16) * 0.5f, static_cast<float>(i / 128) - 1.5f, sway};
    }

    GLWeather block;
    float apart = 0.0f, out = 0.0f, moved = 0.0f;
    for (const glm::vec2 velocity : {glm::vec2(1.8f, -2.4f), glm::vec2(0.0f, -60.0f)}) {
        for (int moment = 0; moment < 8; ++moment) {
            WeatherData weather;
            weather.seconds       = 0.3 * moment;
            weather.wind.velocity = velocity;
            weather.wind.gusts    = 1.0f;
            weather.wind.travel   = seconds * glm::dvec2(weather.wind.velocity);
            block.update(weather, seconds, glm::vec3(0.0f));
            const std::vector<glm::vec4> read = probes.run("wind", rows);
            for (int i = 0; i < POINTS; ++i) {
                const glm::vec3  at(rows[i]);
                const Math::AABB room = Wind::roomToSway({at, at}, glm::mat4(1.0f), rows[i].w);
                const glm::vec3  past = glm::max(room.min - glm::vec3(read[i]), glm::vec3(read[i]) - room.max);
                apart = std::max(apart, std::abs(read[i].w - glm::length(weather.wind.at({at.x, at.z}))));
                out   = std::max(out, std::max(past.x, std::max(past.y, past.z)));
                moved = std::max(moved, glm::distance(glm::vec3(read[i]), at));
            }
        }
    }
    std::printf("  the GPU's wind within %.5f m/s, a plant's top moved by up to %.2f m\n", apart, moved);
    CHECK(apart < 0.01f);
    CHECK(out <= 1e-4f);
    CHECK(moved > 1.0f);
}

TEST("the harder it blows, the farther a tree leans and swings, and a light wind already stirs its leaves") {
    const Probes probes;
    GLWeather block;
    constexpr float SWAY = 0.04f;
    std::vector<glm::vec4> tree(64);
    tree[0] = {0.0f, 4.0f, 0.0f, SWAY};
    // A leaf beside the stem, and the stem at its height.
    tree[1] = {1.5f, 3.0f, 0.0f, SWAY};
    tree[2] = {0.0f, 3.0f, 0.0f, SWAY};

    float leant = 0.0f, swung = 0.0f;
    for (const float speed : {3.0f, 16.0f, 45.0f}) {
        std::vector<float> tops, leaves;
        // The same gusts and lulls at each speed.
        for (int moment = 0; moment < 6; ++moment) {
            WeatherData weather;
            weather.seconds       = 0.37 * moment;
            weather.wind.velocity = {speed, 0.0f};
            weather.wind.gusts    = 0.8f;
            weather.wind.travel   = {8.0 * moment, 0.0};
            block.update(weather, {}, glm::vec3(0.0f), false);
            const std::vector<glm::vec4> read = probes.run("wind", tree);
            tops.push_back(read[0].x);
            leaves.push_back(read[1].x - read[2].x);
        }
        const auto [lull, gust]  = std::minmax_element(tops.begin(), tops.end());
        const auto [back, forth] = std::minmax_element(leaves.begin(), leaves.end());
        const float swings = *gust - *lull;
        const float stirs  = *forth - *back;
        std::printf("  at %2.0f m/s the top leans by %.3f to %.3f m, and a leaf stirs by %.3f m\n", speed, *lull, *gust, stirs);
        CHECK(*gust > leant);
        CHECK(swings > swung);
        CHECK(stirs > 0.01f);
        leant = *gust;
        swung = swings;
    }
}

TEST("a plant that never moves leans with the wind and so does its shadow, as one that could move does, and stands as before once the air is still") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.6f)));
    scene.environment().sky.sunElevation = 45.0f;
    scene.environment().sky.sunAzimuth   = 180.0f;
    addSun(scene);

    // Stands on its origin, as a plant does.
    MeshAsset stem = engineShape(EngineShapes::CUBE);
    for (Vertex& vertex : stem.vertices) vertex.position.y += 0.5f;
    stem.computeAndSetBounds();
    MaterialAsset bark;
    bark.albedo = {0.8f, 0.1f, 0.1f, 1.0f};
    bark.sway   = 0.4f;
    const EntityId plant = place(scene, r.add(std::move(stem), "test:stem"), r.add(std::move(bark), "test:bark"), glm::vec3(0.0f), {0.2f, 2.0f, 0.2f});
    // Beside it, what the wind leaves alone.
    const EntityId post = place(scene, shapes.cube, material(r, "test:post", {0.1f, 0.1f, 0.8f}), {-1.5f, 1.0f, 0.0f}, {0.2f, 2.0f, 0.2f});
    for (const EntityId fixed : {plant, post}) scene.get<Mesh>(fixed).movable = false;
    const EntityId eye = addEye(scene, {0.0f, 4.0f, 5.0f}, {0.0f, 0.5f, 0.0f});

    const auto blow = [&](float speed) {
        WeatherSettings& weather = scene.environment().weather;
        weather.windSpeed     = speed;
        weather.windDirection = 90.0f;
        weather.gusts         = 0.0f;
        weather.changeSeconds = 0.0f;
    };
    const std::vector<Picture> frames = screen.shots({
        [&] { blow(20.0f); },
        [&] { scene.get<Mesh>(plant).movable = true; },
        [&] {
            scene.get<Mesh>(plant).movable = false;
            blow(0.0f);
        },
    });
    REQUIRE(frames.size() == 4u);

    // Along the height of the plant's top, and across the floor where the shadow of its top lies: how far right the plant's red, or the shadow's dark, is on average.
    const auto middleOf = [&](const Picture& frame, const glm::vec3& world, const auto& counts) {
        const auto y = static_cast<uint32_t>(pixelOf(scene, eye, world).y);
        float sum    = 0.0f, count = 0.0f;
        for (uint32_t x = static_cast<uint32_t>(pixelOf(scene, eye, {-0.7f, world.y, world.z}).x); x < WIDTH; ++x) {
            if (!counts(frame.at(x, y))) continue;
            sum += static_cast<float>(x);
            ++count;
        }
        return count > 0.0f ? sum / count : -1.0f;
    };
    const glm::vec3 top(0.0f, 1.2f, 0.0f);
    const glm::vec3 shade = top - scene.environment().sunDirection() * (top.y / scene.environment().sunDirection().y);
    const auto red  = [](const glm::vec3& pixel) { return pixel.x > 2.0f * pixel.z; };
    const float lightFloor = luminance(frames[0].at(static_cast<uint32_t>(pixelOf(scene, eye, shade + glm::vec3(3.0f, 0.0f, 0.0f)).x), static_cast<uint32_t>(pixelOf(scene, eye, shade).y)));
    const auto dark = [&](const glm::vec3& pixel) { return luminance(pixel) < 0.6f * lightFloor; };

    std::array<glm::vec2, 3> middles;  // The plant's and its shadow's.
    for (size_t i = 0; i < middles.size(); ++i) {
        middles[i] = {middleOf(frames[i], top, red), middleOf(frames[i], shade, dark)};
        std::printf("  the plant at %.1f, its shadow at %.1f, in pixels across\n", middles[i].x, middles[i].y);
        REQUIRE(glm::all(glm::greaterThan(middles[i], glm::vec2(0.0f))));
    }
    const auto [stands, leans, moves] = middles;
    CHECK(glm::all(glm::greaterThan(leans, stands + 10.0f)));
    // A pixel for its flutter, which another moment finds elsewhere.
    CHECK_NEAR(moves, leans, 1.0f);
    CHECK(differing(frames[0], frames[3]) < SAME_SHARE);
}

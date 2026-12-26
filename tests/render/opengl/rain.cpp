// The rain in the picture: the ground it wets, the roofs that keep it off, and what wet ground mirrors.

#include <cmath>
#include <cstdio>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/component/render/mesh.h"
#include "ecs/settings/environment.h"
#include "resource/asset/material_asset.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("rain darkens the ground that lies open and has it mirror what stands there, and leaves it dry under a roof") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    MaterialAsset glow;
    glow.albedo   = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    glow.emission = {3.0f, 0.0f, 0.0f};
    const MaterialHandle white = material(r, "test:white", glm::vec3(0.5f), 0.8f);
    const MaterialHandle red   = r.add(std::move(glow), "test:red");
    const auto fixed = [&](MaterialHandle look, const glm::vec3& at, const glm::vec3& scale) {
        scene.get<Mesh>(place(scene, shapes.cube, look, at, scale)).movable = false;
    };
    fixed(white, {0.0f, -0.5f, 0.0f}, {40.0f, 1.0f, 40.0f});
    constexpr float OPEN = 4.0f, ROOFED = -4.0f;  // The middles of two like places, along X.
    for (const float x : {OPEN, ROOFED}) fixed(red, {x, 1.0f, -2.0f}, {2.0f, 2.0f, 0.2f});
    fixed(white, {ROOFED, 4.0f, 0.0f}, {7.0f, 0.2f, 12.0f});
    Environment& env = scene.environment();
    env.weather.clouds        = 1.0f;
    env.weather.changeSeconds = 0.0f;
    const EntityId eye = addEye(scene, {0.0f, 2.0f, 9.0f}, {0.0f, 1.0f, 0.0f});

    const std::vector<Picture> frames = screen.shots({[&] { env.weather.rain = 1.0f; }});
    REQUIRE(frames.size() == 2u);
    const auto floorAt = [&](const Picture& frame, float x, float z) {
        return frame.mean(Rect::around(pixelOf(scene, eye, {x, 0.0f, z}), 6));
    };
    // Near the eye, which looks down on it: farther off, wet ground mirrors the pale sky.
    const auto darkens = [&](float x) { return 1.0f - floorAt(frames[1], x, 5.0f).y / floorAt(frames[0], x, 5.0f).y; };
    // Where the eye sees the red wall in a mirror on the floor, in steps of 255.
    const auto reddens = [&](float x) {
        const auto over = [&](const Picture& frame) { return floorAt(frame, x, -0.8f).x - floorAt(frame, x, -0.8f).y; };
        return over(frames[1]) - over(frames[0]);
    };
    std::printf("  darker by %.2f in the open and %.2f under the roof, redder by %.0f and %.0f\n", darkens(OPEN), darkens(ROOFED), reddens(OPEN), reddens(ROOFED));
    CHECK(darkens(OPEN) > 0.08f);
    CHECK(std::abs(darkens(ROOFED)) < 0.03f);
    CHECK(reddens(OPEN) > 30.0f);
    CHECK(std::abs(reddens(ROOFED)) < 5.0f);
}

// What a glossy surface mirrors of the scene that the picture shows only in part.

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <glm/glm.hpp>

#include "ecs/settings/environment.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// Each pixel that shows the floor round x, from one place along Z to another that is nearer to the eye.
template<typename Fn>
void eachPixelOfFloor(Scene& scene, EntityId eye, float x, float from, float to, Fn&& fn) {
    const glm::vec2 top    = pixelOf(scene, eye, {x, 0.0f, from});
    const glm::vec2 bottom = pixelOf(scene, eye, {x, 0.0f, to});
    for (uint32_t y = static_cast<uint32_t>(top.y); y < static_cast<uint32_t>(bottom.y); ++y) {
        for (int i = -12; i <= 12; ++i) fn(static_cast<uint32_t>(top.x) + i, y);
    }
}

float brightest(Scene& scene, EntityId eye, const Picture& frame, float x, float from, float to) {
    float most = 0.0f;
    eachPixelOfFloor(scene, eye, x, from, to, [&](uint32_t px, uint32_t py) { most = std::max(most, luminance(frame.at(px, py))); });
    return most;
}

// A room 3 m high behind Z = -1. Its door is 1.4 m wide and 2.1 m high, in the wall that faces the eye.
void addRoom(Scene& scene, const Shapes& shapes, MaterialHandle walls, MaterialHandle back) {
    const auto stand = [&](const glm::vec3& at, const glm::vec3& size) { place(scene, shapes.cube, walls, at, size); };
    for (const float side : {-1.0f, 1.0f}) {
        stand({side * 3.35f, 1.5f, -1.0f}, {5.3f, 3.0f, 0.2f});
        stand({side * 5.9f, 1.5f, -3.5f}, {0.2f, 3.0f, 5.0f});
    }
    stand({0.0f, 2.55f, -1.0f}, {1.4f, 0.9f, 0.2f});
    stand({0.0f, 3.1f, -3.5f}, {12.2f, 0.2f, 5.4f});
    place(scene, shapes.cube, back, {0.0f, 1.5f, -6.0f}, {12.0f, 3.0f, 0.2f});
}

} // namespace

TEST("a floor mirrors no sky where a board hides the wall that it should mirror") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    const MaterialHandle dark = material(screen.resources(), "test:dark", glm::vec3(0.02f), 0.9f);
    addFloor(scene, shapes, material(screen.resources(), "test:floor", glm::vec3(0.02f), 0.1f));
    place(scene, shapes.cube, dark, {0.0f, 6.0f, -6.0f}, {40.0f, 12.0f, 0.2f});
    // It hangs, so the floor's rays to the wall pass under it.
    place(scene, shapes.cube, dark, {0.0f, 2.25f, -2.0f}, {3.0f, 1.5f, 0.2f});
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 6.0f}, {0.0f, 0.5f, 0.0f});

    const Picture frame = screen.shot();
    // The floor before the board, and as much of it aside, where the wall is in plain sight.
    const float before = brightest(scene, eye, frame, 0.0f, -1.5f, 3.0f);
    const float aside  = brightest(scene, eye, frame, -3.0f, -1.5f, 3.0f);
    std::printf("  at most %.0f before the board and %.0f aside\n", before, aside);
    CHECK(before < aside + 6.0f);
}

TEST("a floor before an open door mirrors no sky, though the wall over the door hides the ceiling that it should mirror") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    const MaterialHandle dark = material(screen.resources(), "test:dark", glm::vec3(0.02f), 0.9f);
    addFloor(scene, shapes, material(screen.resources(), "test:floor", glm::vec3(0.02f), 0.1f));
    addRoom(scene, shapes, dark, dark);
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 6.0f}, {0.0f, 0.5f, 0.0f});

    const Picture frame = screen.shot();
    // Where the way to the eye goes in at the door and up to the ceiling, and as much of the floor aside, before the wall.
    const float before = brightest(scene, eye, frame, 0.0f, 1.9f, 2.9f);
    const float aside  = brightest(scene, eye, frame, -1.2f, 1.9f, 2.9f);
    std::printf("  at most %.0f before the door and %.0f aside\n", before, aside);
    CHECK(before < aside + 6.0f);
}

TEST("a floor before an open door mirrors the bright room behind it about as brightly where the wall over the door hides that from the eye") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    addFloor(scene, shapes, material(screen.resources(), "test:floor", glm::vec3(0.02f), 0.1f));
    MaterialAsset glow;
    glow.emission = glm::vec3(1.0f);
    addRoom(scene, shapes, material(screen.resources(), "test:dark", glm::vec3(0.02f), 0.9f), screen.resources().add(std::move(glow), "test:glow"));
    // It looks past the door, whose upper edge so lies slanted in the picture and crosses its pixels.
    const EntityId eye = addEye(scene, {0.0f, 1.0f, 6.0f}, {3.0f, 0.5f, 0.0f});

    const Picture frame = screen.shot();
    const auto mirrored = [&](float z) { return luminance(frame.mean(Rect::around(pixelOf(scene, eye, {0.0f, 0.0f, z}), 2))); };
    // The edge of the wall over the door is mirrored between the two places.
    const float seen   = mirrored(2.4f);
    const float hidden = mirrored(3.2f);
    std::printf("  %.0f where the eye sees the room and %.0f where it does not\n", seen, hidden);
    CHECK(hidden > 0.75f * seen);
}

TEST("the floor far behind a lamp mirrors the sky that the lamp hides, and not the lamp") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    addFloor(scene, shapes, material(screen.resources(), "test:floor", glm::vec3(0.02f), 0.1f));
    MaterialAsset glow;
    glow.emission = glm::vec3(5.0f);
    place(scene, shapes.cube, screen.resources().add(std::move(glow), "test:glow"), {0.0f, 1.75f, 4.0f}, glm::vec3(0.15f));
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 6.0f}, {0.0f, 0.5f, 0.0f});

    const Picture frame = screen.shot();
    // The floor under the lamp, which does mirror it, lies below the picture.
    const float behind = brightest(scene, eye, frame, 0.0f, -6.0f, 0.0f);
    const float aside  = brightest(scene, eye, frame, -3.0f, -6.0f, 0.0f);
    std::printf("  at most %.0f behind the lamp and %.0f aside\n", behind, aside);
    CHECK(behind < aside + 6.0f);
}

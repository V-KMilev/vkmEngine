// What the weather brings to the ground in the picture: rain and snow in the open, by its edge alone under a roof, and none through a house.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/component/render/camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/settings/environment.h"
#include "resource/asset/material_asset.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr float OPEN = 4.0f, ROOFED = -4.0f;  // The middles of two like places, along X.

// A floor with two like places, one of them under a roof, under a closed cover.
struct Court {
    Screen   screen;
    Scene&   scene   = screen.scene();
    Shapes   shapes{screen.resources()};
    EntityId eye;
    bool     movable;  ///< Mesh::movable of all that stands in it.

    explicit Court(float gray, bool mayMove = false) : movable(mayMove) {
        const MaterialHandle stone = material(screen.resources(), "test:stone", glm::vec3(gray), 0.8f);
        stand(stone, {0.0f, -0.5f, 0.0f}, {40.0f, 1.0f, 40.0f});
        stand(stone, {ROOFED, 4.0f, 0.0f}, {7.0f, 0.2f, 12.0f});
        WeatherSettings& weather = scene.environment().weather;
        weather.clouds        = 1.0f;
        weather.changeSeconds = 0.0f;

        eye = addEye(scene, {0.0f, 2.0f, 9.0f}, {0.0f, 1.0f, 0.0f});
    }

    void stand(MaterialHandle look, const glm::vec3& at, const glm::vec3& scale) {
        scene.get<Mesh>(place(scene, shapes.cube, look, at, scale)).movable = movable;
    }

    glm::vec3 floorAt(const Picture& frame, float x, float z) const {
        return frame.mean(Rect::around(pixelOf(scene, eye, {x, 0.0f, z}), 6));
    }
};

} // namespace

TEST("rain darkens the ground that lies open and has it mirror what stands there, and leaves it dry under a roof, whether they may move or not") {
    for (const bool movable : {false, true}) {
        Court court(0.5f, movable);
        MaterialAsset glow;
        glow.albedo   = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
        glow.emission = {3.0f, 0.0f, 0.0f};
        const MaterialHandle red = court.screen.resources().add(std::move(glow), "test:red");
        for (const float x : {OPEN, ROOFED}) court.stand(red, {x, 1.0f, -2.0f}, {2.0f, 2.0f, 0.2f});

        const std::vector<Picture> frames = court.screen.shots({[&] { court.scene.environment().weather.rain = 1.0f; }});
        REQUIRE(frames.size() == 2u);
        // Near the eye, which looks down on it: farther off, wet ground mirrors the pale sky.
        const auto darkens = [&](float x) { return 1.0f - court.floorAt(frames[1], x, 5.0f).y / court.floorAt(frames[0], x, 5.0f).y; };
        // Where the eye sees the red wall in a mirror on the floor, in steps of 255.
        const auto reddens = [&](float x) {
            const auto over = [&](const Picture& frame) { return court.floorAt(frame, x, -0.8f).x - court.floorAt(frame, x, -0.8f).y; };
            return over(frames[1]) - over(frames[0]);
        };
        std::printf("  darker by %.2f in the open and %.2f under the roof, redder by %.0f and %.0f\n", darkens(OPEN), darkens(ROOFED), reddens(OPEN), reddens(ROOFED));
        CHECK(darkens(OPEN) > 0.08f);
        CHECK(std::abs(darkens(ROOFED)) < 0.03f);
        CHECK(reddens(OPEN) > 30.0f);
        CHECK(std::abs(reddens(ROOFED)) < 5.0f);
    }
}

TEST("snow whitens what faces up in the open and no wall, leaves the ground bare under a roof but for a little that is blown in, and flakes fall before a dark wall") {
    Court court(0.05f);
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    court.stand(dark, {OPEN, 1.5f, -2.0f}, {5.0f, 3.0f, 0.2f});

    const std::vector<Picture> frames = court.screen.shots({[&] { court.scene.environment().weather.snow = 1.0f; }});
    REQUIRE(frames.size() == 2u);
    const auto lighter = [&](float x) { return court.floorAt(frames[1], x, 3.0f).y - court.floorAt(frames[0], x, 3.0f).y; };
    // Along the roof's edge, 0.2 m inside it.
    float edge = 0.0f;
    constexpr int STEPS = 12;
    for (int i = 0; i < STEPS; ++i) {
        const Rect spot = Rect::around(pixelOf(court.scene, court.eye, {ROOFED + 3.3f, 0.0f, 0.5f * static_cast<float>(i)}), 2);
        edge += (frames[1].mean(spot).y - frames[0].mean(spot).y) / STEPS;
    }
    // Some of the wall's pixels hold a flake, and the wall between them stays dark.
    const Rect wall = Rect::around(pixelOf(court.scene, court.eye, {OPEN, 1.8f, -1.9f}), 20);
    int flakes = 0, pixels = 0;
    for (uint32_t y = wall.y0; y < wall.y1; ++y) {
        for (uint32_t x = wall.x0; x < wall.x1; ++x, ++pixels) flakes += frames[1].at(x, y).y > frames[0].at(x, y).y + 40.0f;
    }
    const float share = static_cast<float>(flakes) / static_cast<float>(pixels);
    std::printf("  lighter by %.0f in the open, %.0f under the roof and %.0f by its edge, flakes on %.3f of the wall\n", lighter(OPEN), lighter(ROOFED), edge, share);
    CHECK(lighter(OPEN) > 60.0f);
    // The flakes before it are seen there too.
    CHECK(lighter(ROOFED) < 0.2f * lighter(OPEN));
    CHECK(edge < 0.25f * lighter(OPEN));
    CHECK(share > 0.01f);
    CHECK(share < 0.5f);
}

TEST("rain that the wind drives onto a house comes neither into it nor out of its other side, whether the house may move or not") {
    struct Case { bool movable; float windSpeed; };
    for (const Case& tried : {Case{false, 14.0f}, Case{false, 30.0f}, Case{true, 30.0f}}) {
        Court court(0.05f, tried.movable);
        const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
        // Closed all round, with a room in it, from x = 10 to 16 and up to y = 12.
        for (const float x : {10.1f, 15.9f}) court.stand(dark, {x, 6.0f, 0.0f}, {0.2f, 12.0f, 12.0f});
        for (const float z : {-5.9f, 5.9f}) court.stand(dark, {13.0f, 6.0f, z}, {6.0f, 12.0f, 0.2f});
        court.stand(dark, {13.0f, 11.9f, 0.0f}, {6.0f, 0.2f, 12.0f});
        // What the eye looks at on either side of it.
        for (const float x : {8.0f, 18.0f}) court.stand(dark, {x, 3.0f, -3.0f}, {4.0f, 6.0f, 0.2f});

        const auto standAt = [&](float x) {
            Transform& pose = court.scene.get<Transform>(court.eye);
            pose.position = {x, 1.8f, 1.0f};
            pose.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        };
        const auto blowOnto = [&] {
            WeatherSettings& weather = court.scene.environment().weather;
            weather.rain          = 1.0f;
            weather.windSpeed     = tried.windSpeed;
            weather.windDirection = 90.0f;
            weather.gusts         = 0.0f;
        };
        const auto wait = [] {};
        const std::vector<Picture> frames = court.screen.shots({
            [&] { blowOnto(); standAt(13.0f); }, wait,
            [&] { standAt(9.0f); }, wait,
            [&] { standAt(17.0f); }, wait
        });
        REQUIRE(frames.size() == 7u);
        // Of the wall before the eye, away from the house's own edge, which drips. A streak between them moves from one frame to the next.
        const Rect wall    = {WIDTH / 2, HEIGHT / 8, 3 * WIDTH / 4, HEIGHT / 2};
        const float inside = differing(frames[1], frames[2], 2);
        const float before = differing(frames[3], frames[4], 2, wall);
        const float behind = differing(frames[5], frames[6], 2, wall);
        std::printf("  streaks on %.4f of the picture inside, on %.4f of the wall in the wind and %.4f in the lee\n", inside, before, behind);
        CHECK(inside == 0.0f);
        CHECK(before > 0.02f);
        // The top of the wall it looks at drips down before it.
        CHECK(behind < 0.1f * before);
    }
}

TEST("nothing falls in a large closed hall, however far one sees in it") {
    for (const bool snows : {false, true}) {
        Court court(0.05f);
        const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
        for (const float x : {1.1f, 18.9f}) court.stand(dark, {x, 3.0f, -7.0f}, {0.2f, 6.0f, 24.0f});
        for (const float z : {-18.9f, 4.9f}) court.stand(dark, {10.0f, 3.0f, z}, {18.0f, 6.0f, 0.2f});
        court.stand(dark, {10.0f, 5.9f, -7.0f}, {18.0f, 0.2f, 24.0f});
        Transform& pose = court.scene.get<Transform>(court.eye);
        pose.position = {10.0f, 1.7f, 4.0f};
        pose.rotation = glm::quatLookAt(glm::normalize(glm::vec3(0.0f, 0.8f, -22.0f)), glm::vec3(0.0f, 1.0f, 0.0f));
        WeatherSettings& weather = court.scene.environment().weather;
        (snows ? weather.snow : weather.rain) = 1.0f;
        weather.windSpeed = 20.0f;
        const std::vector<Picture> frames = court.screen.shots({[] {}, [] {}});
        REQUIRE(frames.size() == 3u);
        const float moving = differing(frames[1], frames[2], 2);
        std::printf("  %s: %.4f of the picture moves\n", snows ? "snow" : "rain", moving);
        CHECK(moving == 0.0f);
    }
}

TEST("what is far off in a downpour fades into the sky over it, however bright the scene shows its sky") {
    Court court(0.05f);
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.02f), 0.9f);
    court.stand(dark, {0.0f, 0.0f, -900.0f}, {3000.0f, 300.0f, 1.0f});
    court.scene.get<Camera>(court.eye).zFar = 2000.0f;
    WeatherSettings& weather = court.scene.environment().weather;
    weather.rain = 1.0f;
    const std::vector<Picture> frames = court.screen.shots({[&] { court.scene.environment().sky.intensity *= 0.3f; }});
    REQUIRE(frames.size() == 2u);
    for (const Picture& frame : frames) {
        const float wall = luminance(frame.mean(Rect::around(pixelOf(court.scene, court.eye, {120.0f, 120.0f, -899.0f}), 8)));
        const float over = luminance(frame.mean(Rect::around(pixelOf(court.scene, court.eye, {120.0f, 200.0f, -899.0f}), 8)));
        std::printf("  the far wall %.0f, the sky over it %.0f\n", wall, over);
        CHECK(over > 40.0f);
        CHECK(std::abs(wall / over - 1.0f) < 0.25f);
    }
}

TEST("rain is seen in a view without perspective too") {
    Court court(0.05f);
    const auto wait = [] {};
    const std::vector<Picture> frames = court.screen.shots({
        [&] { court.scene.environment().weather.rain = 1.0f; }, wait,
        [&] {
            Camera& lens = court.scene.get<Camera>(court.eye);
            lens.projection  = ProjectionType::Orthographic;
            lens.orthoHeight = 1.0f;
        }, wait
    });
    REQUIRE(frames.size() == 5u);
    const float usual = differing(frames[1], frames[2]);
    const float level = differing(frames[3], frames[4]);
    std::printf("  it moves in %.3f of the picture, and in %.3f of one without perspective\n", usual, level);
    CHECK(usual > 0.005f);
    CHECK(level > 0.7f * usual);
}

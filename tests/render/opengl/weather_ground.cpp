// What the weather brings to the ground in the picture: rain and snow in the open, by its edge alone under a roof, and none through a house.

#include <algorithm>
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
    Scene&   scene = screen.scene();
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

    // What a weather that has lasted leaves behind, in air that is clear again: in play, as a frozen world takes the new weather whole. It calls each before every frame.
    Picture after(float rain, float snow, const std::function<void()>& each = [] {}) {
        WeatherSettings& weather = scene.environment().weather;
        weather.rain = rain;
        weather.snow = snow;
        Picture left;
        screen.play(4, [&](int frame) {
            each();
            if (frame == 1) weather.rain = weather.snow = 0.0f;
            if (frame == 4) left = screen.picture();
        });
        return left;
    }
};

// The share of a wall of one color that thin bright lines cross: haze that drifts before it is wider than they are.
float streaksOn(const Picture& frame, const Rect& wall) {
    constexpr uint32_t APART = 8;
    constexpr float OVER = 8.0f;
    int streaks = 0, pixels = 0;
    for (uint32_t y = wall.y0; y < wall.y1; ++y) {
        for (uint32_t x = wall.x0; x < wall.x1; ++x, ++pixels) {
            const float here  = frame.at(x, y).y;
            const float sides = std::max(frame.at(x - APART, y).y, frame.at(x + APART, y).y);
            const float ends  = std::max(frame.at(x, y - APART).y, frame.at(x, y + APART).y);
            streaks += here > std::min(sides, ends) + OVER;
        }
    }
    return static_cast<float>(streaks) / static_cast<float>(pixels);
}

} // namespace

TEST("rain darkens the ground that lies open and has it mirror what stands there, and leaves it dry under a roof, whether they may move or not") {
    for (const bool movable : {false, true}) {
        const auto left = [movable](float rain) {
            Court court(0.5f, movable);
            court.standRedWalls();
            const Picture frame = court.after(rain, 0.0f);
            struct Place { float light, red; };
            // Near the eye, which looks down on it: farther off, wet ground mirrors the pale sky. And where the eye sees the red wall in a mirror on the floor.
            const auto at = [&](float x) { return Place{court.floorAt(frame, x, 5.0f).y, redness(court.floorAt(frame, x, -0.8f))}; };
            return std::pair{at(OPEN), at(ROOFED)};
        };
        const auto [dryOpen, dryRoofed] = left(0.0f);
        // A rain that wets the ground whole, from clouds that are hardly darker for it: the sky's light is not worked out anew in these few frames.
        const auto [wetOpen, wetRoofed] = left(0.2f);
        const float open   = darker(wetOpen.light, dryOpen.light);
        const float roofed = darker(wetRoofed.light, dryRoofed.light);
        std::printf("  darker by %.2f in the open and %.2f under the roof, redder by %.0f and %.0f\n", open, roofed, wetOpen.red - dryOpen.red, wetRoofed.red - dryRoofed.red);
        CHECK(open > DARKENS);
        CHECK(std::abs(roofed) < STRAYS);
        CHECK(wetOpen.red - dryOpen.red > MIRRORS);
        CHECK(std::abs(wetRoofed.red - dryRoofed.red) < DRY);
    }
}

TEST("rain that falls straight down wets the ground right up to the foot of a wall") {
    // How light the floor is at places along the foot of a wall that stands askew, so that each lies elsewhere in the map of what is open, and last in the open.
    const auto left = [](float rain) {
        Court court(0.5f);
        const glm::vec3 middle(OPEN + 0.5f, 0.5f, 0.0f);
        const glm::quat askew = glm::angleAxis(glm::radians(20.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        place(court.scene, court.shapes.cube, material(court.screen.resources(), "test:wall", glm::vec3(0.5f)), middle, {0.2f, 1.0f, 3.0f}, askew);
        court.scene.environment().weather.windSpeed = 0.0f;
        court.lookDown();
        const Picture frame = court.after(rain, 0.0f);
        const auto light = [&](float from, float along) {
            return frame.mean(Rect::around(pixelOf(court.scene, court.eye, middle + askew * glm::vec3(-0.1f - from, -0.5f, along)), 1)).y;
        };
        std::vector<float> seen;
        for (float along = -1.0f; along <= 1.0f; along += 0.1f) seen.push_back(light(0.06f, along));
        seen.push_back(light(1.0f, 0.0f));
        return seen;
    };
    const std::vector<float> dry = left(0.0f);
    const std::vector<float> wet = left(0.2f);
    float foot = 1.0f;
    for (size_t i = 0; i + 1 < dry.size(); ++i) foot = std::min(foot, darker(wet[i], dry[i]));
    const float open = darker(wet.back(), dry.back());
    std::printf("  darker by %.2f in the open, and by %.2f at the least along the foot\n", open, foot);
    CHECK(open > DARKENS);
    CHECK(foot > 0.8f * open);
}

TEST("a floor that moves along under a roof of its own stays dry, and free of snow") {
    struct Seen { float light, red; };
    const auto left = [](float rain, float snow) {
        Court court(0.5f, true);
        const MaterialHandle gray = material(court.screen.resources(), "test:wagon", glm::vec3(0.5f));
        const std::array<EntityId, 3> wagon{
            place(court.scene, court.shapes.cube, gray, {OPEN, 0.1f, 4.0f}, {5.0f, 0.2f, 5.0f}),
            place(court.scene, court.shapes.cube, gray, {OPEN, 3.5f, 4.0f}, {5.0f, 0.2f, 5.0f}),
            place(court.scene, court.shapes.cube, court.glow(), {OPEN, 2.0f, 2.0f}, {2.0f, 2.0f, 0.2f})
        };
        const Picture frame = court.after(rain, snow, [&] {
            for (const EntityId part : wagon) court.scene.get<Transform>(part).position.x += 0.02f;
        });
        const glm::vec3 floor = frame.mean(Rect::around(pixelOf(court.scene, court.eye, {OPEN, 0.2f, 3.2f}), 6));
        return Seen{floor.y, redness(floor)};
    };
    const Seen dry    = left(0.0f, 0.0f);
    const Seen wet    = left(0.2f, 0.0f);
    const Seen snowed = left(0.0f, 1.0f);
    const float white = -darker(snowed.light, dry.light);
    std::printf("  redder by %.0f after rain, and lighter by %.2f after snow\n", wet.red - dry.red, white);
    CHECK(std::abs(wet.red - dry.red) < DRY);
    CHECK(std::abs(white) < STRAYS);
}

TEST("a gale drives the rain in under a roof by its edge, and a pane there keeps it out") {
    // How light the floor is 0.6 m in from the front edge, as far in from the side edge behind a pane, and in the middle.
    struct Seen { float edge, paned, middle; };
    const auto left = [](float rain) {
        Court court(0.5f);
        // Thinner than a place of the map that says how far in the rain comes, and between the middles of two.
        court.stand(material(court.screen.resources(), "test:pane", glm::vec3(0.5f)), {ROOFED + 3.4f, 2.0f, -0.25f}, {0.04f, 4.0f, 11.5f});
        court.scene.environment().weather.windSpeed = 20.0f;
        const Picture frame = court.after(rain, 0.0f);
        const auto light = [&](float x, float z) { return court.floorAt(frame, x, z).y; };
        return Seen{light(ROOFED, 5.4f), light(ROOFED + 2.8f, 4.0f), light(ROOFED, 2.0f)};
    };
    const Seen dry     = left(0.0f);
    const Seen wet     = left(0.2f);
    const float edge   = darker(wet.edge, dry.edge);
    const float paned  = darker(wet.paned, dry.paned);
    const float middle = darker(wet.middle, dry.middle);
    std::printf("  darker by %.2f at the edge, %.2f behind the pane and %.2f in the middle\n", edge, paned, middle);
    CHECK(edge > DARKENS);
    CHECK(std::abs(paned) < STRAYS);
    CHECK(std::abs(middle) < STRAYS);
}

TEST("wet ground mirrors a wall without a sharp edge at its top, and dries in patches") {
    const auto after = [](float rain, const std::function<void(const Court&, const Picture&)>& look) {
        Court court(0.5f);
        court.standRedWalls();
        look(court, court.after(rain, 0.0f));
    };
    // The wall is as high as the eye, so its top is mirrored half way between them. How far the mirror fades there from a row of the picture to the next but one.
    float whole = 0.0f, steepest = 0.0f;
    after(0.2f, [&](const Court& court, const Picture& frame) {
        const glm::uvec2 top(pixelOf(court.scene, court.eye, {0.5f * OPEN, 0.0f, 3.55f}));
        std::array<float, 40> rows{};
        for (uint32_t i = 0; i < rows.size(); ++i) {
            const uint32_t y = top.y - 24 + i;
            rows[i] = redness(frame.mean({top.x - 6, y, top.x + 7, y + 1}));
            whole   = std::max(whole, rows[i]);
            if (i >= 2) steepest = std::max(steepest, rows[i - 2] - rows[i]);
        }
    });
    // So light a rain leaves the ground as wet as it is 40 seconds after a harder one. Over all the floor that mirrors the wall, from its foot toward the eye.
    float most = 0.0f, least = 255.0f;
    after(0.04f, [&](const Court& court, const Picture& frame) {
        for (float x = 3.2f; x < 4.9f; x += 0.4f) {
            for (float on = 0.05f; on < 0.46f; on += 0.05f) {
                const glm::vec3 floor = glm::mix(glm::vec3(x, 0.0f, -1.9f), glm::vec3(0.0f, 0.0f, 9.0f), on);
                const float red = redness(frame.mean(Rect::around(pixelOf(court.scene, court.eye, floor), 2)));
                most  = std::max(most, red);
                least = std::min(least, red);
            }
        }
    });
    std::printf("  red by %.0f and fading by %.0f at the most in two rows; half dry by %.0f to %.0f\n", whole, steepest, least, most);
    CHECK(whole > MIRRORS);
    // A ray stands for two by two pixels, so a sharp edge falls by a half at the least in two rows.
    CHECK(steepest < 0.35f * whole);
    // What lies low is as wet as ever, while a floor that dried evenly would mirror less than half as much.
    CHECK(most > 0.7f * whole);
    CHECK(least < DRY);
}

TEST("a wet street mirrors the sky between its houses, down its middle") {
    // Between two dark houses, toward the bright sky at the street's end, on ground that is wet and holds no puddle.
    Court court(0.3f);
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.02f), 0.8f);
    for (const float side : {-2.5f, 2.5f}) court.stand(dark, {OPEN + side, 4.0f, -4.0f}, {0.4f, 8.0f, 30.0f});
    Transform& pose = court.scene.get<Transform>(court.eye);
    pose.position = {OPEN, 1.7f, 9.0f};
    pose.rotation = glm::quatLookAt(glm::normalize(glm::vec3(0.0f, -0.15f, -1.0f)), glm::vec3(0.0f, 1.0f, 0.0f));
    const Picture wet = court.after(0.2f, 0.0f);
    const auto at = [&](float side) { return luminance(court.floorAt(wet, OPEN + side, 0.0f)); };
    const float middle = at(0.0f), sides = 0.5f * (at(-1.9f) + at(1.9f));
    std::printf("  the street is as bright as %.0f down its middle and %.0f at its sides\n", middle, sides);
    CHECK(middle > 1.5f * sides);
}

TEST("wet ground shows the open sky without an edge, also where something hides that sky from the eye or it lies outside the picture") {
    // A board near the eye hides a part of the sky that the ground far behind it mirrors.
    Court court(0.3f);
    court.scene.environment().weather.clouds = 0.3f;
    court.stand(material(court.screen.resources(), "test:dark", glm::vec3(0.02f), 0.8f), {OPEN, 2.4f, 4.0f}, {0.8f, 1.0f, 0.1f});
    Transform& pose = court.scene.get<Transform>(court.eye);
    pose.position = {OPEN, 1.7f, 9.0f};
    pose.rotation = glm::quatLookAt(glm::normalize(glm::vec3(0.0f, -0.15f, -1.0f)), glm::vec3(0.0f, 1.0f, 0.0f));
    const Picture wet = court.after(0.2f, 0.0f);

    // Along one row, from the left edge of the picture to short of the floor's end.
    constexpr uint32_t STEP = 8;
    const glm::uvec2 end(pixelOf(court.scene, court.eye, {OPEN + 11.0f, 0.0f, -12.0f}));
    float steepest = 0.0f, last = 0.0f;
    for (uint32_t x = 0; x + STEP <= end.x; x += STEP) {
        const float light = luminance(wet.mean({x, end.y - 1, x + STEP, end.y + 2}));
        if (x > 0) steepest = std::max(steepest, std::abs(light - last));
        last = light;
    }
    std::printf("  its light changes by %.0f at the most from one place to the next\n", steepest);
    CHECK(last > 100.0f);
    CHECK(steepest < 10.0f);
}

TEST("a lamp lies in a puddle as a soft light, and not as a hard white ball") {
    Court court(0.05f);
    // Its image lies in standing water, clear of the stone that is only wet.
    const glm::vec3 lamp(OPEN + 0.5f, 1.2f, 3.5f);
    addLamp(court.scene, lamp, glm::vec3(1.0f), 2.0f, 10.0f);
    const Picture still = court.after(1.0f, 0.0f);

    const glm::vec3 eye   = court.scene.get<Transform>(court.eye).position;
    const glm::vec3 image = glm::mix(eye, lamp * glm::vec3(1.0f, -1.0f, 1.0f), eye.y / (eye.y + lamp.y));
    const Rect middle     = Rect::around(pixelOf(court.scene, court.eye, image), 4);
    const float mean      = luminance(still.mean(middle));
    float brightest = 0.0f;
    for (uint32_t y = middle.y0; y < middle.y1; ++y) {
        for (uint32_t x = middle.x0; x < middle.x1; ++x) brightest = std::max(brightest, luminance(still.at(x, y)));
    }
    std::printf("  it is as bright as %.0f there, and %.0f on average round its middle\n", brightest, mean);
    CHECK(brightest > 60.0f);
    CHECK(mean > 0.7f * brightest);
}

TEST("puddles stand on wide ground whether it may move or not, and not on small things that may") {
    // The ground far beyond the roof, seen from low over it: puddles mirror the sky there in scraps, and a wet film blurs it.
    const auto far = [](bool movable, bool tiled) {
        Court court(0.5f, movable);
        const MaterialHandle stone = material(court.screen.resources(), "test:tile", glm::vec3(0.5f), 0.8f);
        for (float x = -18.0f; tiled && x <= 18.0f; x += 3.0f) {
            for (float z = -18.0f; z <= 0.0f; z += 3.0f) court.stand(stone, {x, 0.0f, z}, {3.0f, 0.02f, 3.0f});
        }
        Transform& pose = court.scene.get<Transform>(court.eye);
        pose.position = {OPEN, 1.6f, 5.0f};
        pose.rotation = glm::quatLookAt(glm::normalize(glm::vec3(0.0f, -1.6f, -5.0f)), glm::vec3(0.0f, 1.0f, 0.0f));
        const Picture frame = court.after(1.0f, 0.0f);
        const auto row = [&](float z) { return static_cast<uint32_t>(pixelOf(court.scene, court.eye, {OPEN, 0.0f, z}).y); };
        return std::pair{frame, Rect{0, row(-18.0f), WIDTH, row(-12.0f)}};
    };
    const auto [still, strip] = far(false, false);
    const float moves = meanApart(still, far(true, false).first, strip);
    const float tiles = meanApart(still, far(true, true).first, strip);
    std::printf("  the same ground that may move is %.2f apart, and one of small tiles %.2f\n", moves, tiles);
    CHECK(moves < 1.0f);
    CHECK(tiles > 3.0f);
}

TEST("fog hides what stands in the open, and not what stands under a roof with the eye") {
    // How much of the contrast of a white wall before a black one is left at 7 m.
    const auto seen = [](float x) {
        const auto contrast = [x](float fog) {
            Court court(0.5f);
            court.stand(material(court.screen.resources(), "test:black", glm::vec3(0.0f), 0.8f), {x, 2.0f, -2.2f}, {6.0f, 4.0f, 0.2f});
            court.stand(material(court.screen.resources(), "test:white", glm::vec3(0.9f), 0.8f), {x, 1.0f, -2.0f}, {1.0f, 2.0f, 0.2f});
            court.scene.environment().weather.fog = fog;
            Transform& pose = court.scene.get<Transform>(court.eye);
            pose.position = {x, 1.0f, 5.0f};
            pose.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            const Picture frame = court.after(0.0f, 0.0f);
            const auto at = [&](float side) { return frame.mean(Rect::around(pixelOf(court.scene, court.eye, {x + side, 1.0f, -1.9f}), 6)).y; };
            return at(0.0f) - at(1.5f);
        };
        return contrast(1.0f) / contrast(0.0f);
    };
    const float open   = seen(OPEN);
    const float roofed = seen(ROOFED);
    std::printf("  %.2f of the contrast is left in the open, %.2f under the roof\n", open, roofed);
    CHECK(open < 0.4f);
    CHECK(roofed > 0.8f);
}

TEST("snow whitens what faces up in the open and no wall, and leaves the ground bare under a roof but for a little that is blown in") {
    const auto left = [](float snow) {
        Court court(0.05f);
        const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
        court.stand(dark, {OPEN, 1.5f, -2.0f}, {5.0f, 3.0f, 0.2f});
        const MaterialHandle gray = material(court.screen.resources(), "test:gray", glm::vec3(0.5f), 0.8f);
        showPosed(court.scene, court.screen.resources(), place(court.scene, court.shapes.cube, gray, {OPEN - 2.0f, 0.5f, 3.0f}));
        const Picture frame = court.after(0.0f, snow);
        // Along the roof's edge, 0.2 m inside it.
        float edge = 0.0f;
        constexpr int STEPS = 12;
        for (int i = 0; i < STEPS; ++i) {
            edge += frame.mean(Rect::around(pixelOf(court.scene, court.eye, {ROOFED + 3.3f, 0.0f, 0.5f * static_cast<float>(i)}), 2)).y / STEPS;
        }
        const float wall = frame.mean(Rect::around(pixelOf(court.scene, court.eye, {OPEN, 1.8f, -1.9f}), 20)).y;
        return glm::vec4(court.floorAt(frame, OPEN, 3.0f).y, court.floorAt(frame, ROOFED, 3.0f).y, edge, wall);
    };
    const glm::vec4 lighter = left(1.0f) - left(0.0f);
    std::printf("  lighter by %.0f in the open, %.0f under the roof, %.0f by its edge and %.0f on the wall\n", lighter.x, lighter.y, lighter.z, lighter.w);
    CHECK(lighter.x > 60.0f);
    CHECK(lighter.y < 0.05f * lighter.x);
    CHECK(lighter.z < 0.25f * lighter.x);
    CHECK(lighter.w < 0.1f * lighter.x);
}

TEST("flakes fall before a dark wall, and hide some of it") {
    Court court(0.05f);
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    court.stand(dark, {OPEN, 1.5f, -2.0f}, {5.0f, 3.0f, 0.2f});
    court.scene.environment().weather.snow = 0.3f;
    const std::vector<Picture> frames = court.screen.shots({[] {}, [] {}});
    REQUIRE(frames.size() == 3u);
    const float moving = differing(frames[1], frames[2], 20, Rect::around(pixelOf(court.scene, court.eye, {OPEN, 1.8f, -1.9f}), 20));
    std::printf("  on %.3f of the wall\n", moving);
    CHECK(moving > 0.01f);
    CHECK(moving < 0.5f);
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
            [&] { standAt(9.4f); }, wait,
            [&] { standAt(16.6f); }, wait
        });
        REQUIRE(frames.size() == 7u);
        // Of the wall before the eye: a meter of it beside the house, under the height from which the wind closes again behind it.
        const auto besideHouse = [&](float x) {
            standAt(x);
            const Rect high = Rect::around(pixelOf(court.scene, court.eye, {x - 0.3f, 4.0f, -2.9f}), 1);
            const Rect low  = Rect::around(pixelOf(court.scene, court.eye, {x + 0.4f, 1.0f, -2.9f}), 1);
            return Rect{high.x0, high.y0, low.x1, low.y1};
        };
        const float inside = differing(frames[1], frames[2], 2);
        const float before = streaksOn(frames[4], besideHouse(9.4f));
        const float behind = streaksOn(frames[6], besideHouse(16.6f));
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

// What the weather brings to the ground in the picture: rain and snow in the open, by its edge alone under a roof, and none through a house.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "core/frame/weather/wind.h"
#include "ecs/component/landscape/water.h"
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
        // What the weather does is seen as well without a baked light, which would take longer to work out than all the frames.
        screen.resources().edit(shapes.cube).lightmapUVs.clear();
        const MaterialHandle stone = material(screen.resources(), "test:stone", glm::vec3(gray), 0.8f);
        stand(stone, {0.0f, -0.5f, 0.0f}, {40.0f, 1.0f, 40.0f});
        stand(stone, {ROOFED, 4.0f, 0.0f}, {7.0f, 0.2f, 12.0f});
        WeatherSettings& weather = scene.environment().weather;
        weather.clouds        = 1.0f;
        weather.changeSeconds = 0.0f;

        eye = addEye(scene, {0.0f, 2.0f, 9.0f}, {0.0f, 1.0f, 0.0f});
    }

    // As in a game, where what may not move carries a baked light.
    void bakeLight() { screen.resources().edit(shapes.cube).lightmapUVs = engineShape(EngineShapes::CUBE).lightmapUVs; }

    void stand(MaterialHandle look, const glm::vec3& at, const glm::vec3& scale) {
        scene.get<Mesh>(place(scene, shapes.cube, look, at, scale)).movable = movable;
    }

    // Red, in a light of its own.
    MaterialHandle glow() {
        MaterialAsset look;
        look.albedo   = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
        look.emission = {3.0f, 0.0f, 0.0f};
        return screen.resources().add(std::move(look), "test:red");
    }

    // A red wall in both places, for the floor before it to mirror.
    void standRedWalls() {
        const MaterialHandle red = glow();
        for (const float x : {OPEN, ROOFED}) stand(red, {x, 1.0f, -2.0f}, {2.0f, 2.0f, 0.2f});
    }

    // Has the eye look at the middle of the open place from above.
    void lookDown() {
        const glm::vec3 at(OPEN, 6.0f, 4.0f);
        Transform& pose = scene.get<Transform>(eye);
        pose.position = at;
        pose.rotation = glm::quatLookAt(glm::normalize(glm::vec3(OPEN, 0.0f, 0.0f) - at), glm::vec3(0.0f, 1.0f, 0.0f));
    }

    // Pictures from the start on, as a weather is there whole from the first frame.
    std::vector<Picture> shots(const std::vector<std::function<void()>>& changes) {
        constexpr int SETTLES = 4;
        return screen.shots(changes, SETTLES, SETTLES);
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

struct Step {
    std::function<void()> change;
    int                   frames = 0;     ///< That pass at the least before the next step.
    bool                  rests  = true;  ///< Whether the next one waits until the renderer has worked out what this changed, and a frame has shown it.
};

// Plays @p steps, in frames of @p ticks.
void playThrough(Screen& screen, const std::vector<Step>& steps, int ticks) {
    constexpr int SHOWN = 3;
    int passed = 0, rested = 0;
    size_t next = 0;
    screen.play(100 * SHOWN * static_cast<int>(steps.size()), [&](int) {
        ++passed;
        rested = screen.readiness().rests ? rested + 1 : 0;
        const Step last = next > 0 ? steps[next - 1] : Step{};
        if ((last.rests && rested < SHOWN) || passed < last.frames) return;
        screen.hurry(steps[next].rests);
        steps[next++].change();
        if (next == steps.size()) return screen.finish();
        passed = rested = 0;
    }, ticks);
}

float darker(float wet, float dry) {
    return 1.0f - wet / dry;
}

// The gray stone drinks away nearly half of its color, and the film on it adds a sixth of the sky. That leaves it a tenth darker, of which this is the half.
constexpr float DARKENS = 0.05f;
constexpr float STRAYS  = 0.03f;  // The clouds that rain are a little darker, and what stays dry with them.

// How much of the red wall a place of the gray floor mirrors, in steps of 255.
float redness(const glm::vec3& floor) {
    return floor.x - floor.y;
}

constexpr float MIRRORS = 30.0f;  // Less than a third of what wet ground mirrors of that wall, and still red to anybody.
constexpr float DRY     = 5.0f;   // Dry ground mirrors no more of it.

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
            if (!movable) court.bakeLight();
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

TEST("none of the snow that a gale blows over a roof shows on its underside, but what blows before the roof does, and so does a fog that lies indoors") {
    struct Seen { float underside, post; };
    // How bright the air is before black things: the underside of the roof 3 m from its front edge, and a post at that edge.
    const auto from = [](float z, float fogIndoors) {
        Court court(0.5f);
        // Black at every angle.
        const MaterialHandle black = material(court.screen.resources(), "test:black", glm::vec3(0.0f), 1.0f, 1.0f);
        court.stand(black, {ROOFED, 3.88f, 0.0f}, {7.0f, 0.04f, 12.0f});
        court.stand(black, {ROOFED + 1.5f, 2.0f, 6.1f}, {0.5f, 4.0f, 0.1f});
        WeatherSettings& weather = court.scene.environment().weather;
        weather.fog        = fogIndoors;
        weather.fogIndoors = 1.0f;
        weather.windSpeed  = 30.0f;
        const glm::vec3 at(ROOFED, 1.0f, z), underside(ROOFED, 3.86f, 3.0f);
        Transform& pose = court.scene.get<Transform>(court.eye);
        pose.position = at;
        pose.rotation = glm::quatLookAt(glm::normalize(underside - at), glm::vec3(0.0f, 1.0f, 0.0f));
        const Picture frame = court.after(0.0f, 1.0f);
        const auto light = [&](const glm::vec3& point) { return luminance(frame.mean(Rect::around(pixelOf(court.scene, court.eye, point), 6))); };
        return Seen{light(underside), light({ROOFED + 1.5f, 2.5f, 6.15f})};
    };
    const float under   = from(5.5f, 0.0f).underside;
    const float indoors = from(5.5f, 0.7f).underside;
    const Seen  outside = from(12.0f, 0.0f);
    std::printf("  %.1f on the underside from under it and %.1f with fog indoors; from the open %.1f, and %.1f on the post\n", under, indoors, outside.underside, outside.post);
    CHECK(under < 1.0f);
    CHECK(indoors > 20.0f);
    CHECK(outside.post > 20.0f);
    CHECK(outside.underside > 0.7f * outside.post);
}

TEST("the snow that a gale tears off a roof does not hang under its edge: the air before a wall there does not flash as one walks up to it") {
    constexpr float WALL = 5.7f;  // The roof ends at 6.
    Court court(0.5f);
    court.stand(material(court.screen.resources(), "test:black", glm::vec3(0.0f), 1.0f, 1.0f), {ROOFED, 2.0f, WALL - 0.1f}, {6.0f, 4.0f, 0.2f});
    WeatherSettings& weather = court.scene.environment().weather;
    weather.snow      = 1.0f;
    weather.windSpeed = Wind::HARDEST;
    const auto stand = [&](int frame) {
        Transform& pose = court.scene.get<Transform>(court.eye);
        pose.position = {ROOFED, 1.7f, WALL + 3.8f - 0.03f * static_cast<float>(frame)};
        pose.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    };
    stand(0);
    float last = 0.0f, most = 0.0f, brightest = 0.0f;
    court.screen.play(60, [&](int frame) {
        // No flake is left to fall, but the ground stays white.
        if (frame == 1) weather.snow = 0.0f;
        const float now = luminance(court.screen.picture().mean(Rect::around(pixelOf(court.scene, court.eye, {ROOFED, 1.7f, WALL}), 12)));
        if (frame > 3) most = std::max(most, std::abs(now - last));
        if (frame > 2) brightest = std::max(brightest, now);
        last = now;
        stand(frame);
    });
    std::printf("  the air is %.0f at the brightest, and jumps by %.1f at the most from one frame to the next\n", brightest, most);
    CHECK(brightest > 20.0f);
    // The wisps that fly by change it by less than a quarter.
    CHECK(most < 0.35f * brightest);
}

TEST("a gale lifts dust of the fog's color off the ground: it glows before what is low, and not before what is high") {
    struct Seen { glm::vec3 low, high; };
    // The light of a red fog before a black wall 7 m away, 30 cm and 3 m above the ground.
    const auto in = [](float windSpeed) {
        Court court(0.5f);
        court.stand(material(court.screen.resources(), "test:black", glm::vec3(0.0f), 1.0f, 1.0f), {OPEN, 2.0f, -2.2f}, {6.0f, 4.0f, 0.2f});
        WeatherSettings& weather = court.scene.environment().weather;
        weather.fog       = 0.5f;
        weather.fogColor  = {1.0f, 0.0f, 0.0f};
        weather.windSpeed = windSpeed;
        Transform& pose = court.scene.get<Transform>(court.eye);
        pose.position = {OPEN, 1.0f, 5.0f};
        pose.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        const Picture frame = court.after(0.0f, 0.0f);
        const auto at = [&](float height) { return frame.mean(Rect::around(pixelOf(court.scene, court.eye, {OPEN, height, -2.1f}), 6)); };
        return Seen{at(0.3f), at(3.0f)};
    };
    const Seen still = in(0.0f);
    const Seen gale  = in(Wind::HARDEST);
    std::printf("  red %.0f low and %.0f high in still air, %.0f and %.0f in a gale, with %.0f of green\n", still.low.x, still.high.x, gale.low.x, gale.high.x, gale.low.y);
    CHECK_NEAR(still.low.x, still.high.x, 0.1f * still.high.x);
    // Half as much light again, of which the picture shows a fifth.
    CHECK(gale.low.x > 1.1f * gale.high.x);
    CHECK(gale.low.y < 0.1f * gale.low.x);
}

TEST("snow whitens what faces up in the open and no wall, under a roof the ground by its edge alone, less the farther in, and leaves a figure as it was") {
    const auto left = [](float snow) {
        Court court(0.05f);
        court.bakeLight();
        const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
        court.stand(dark, {OPEN, 1.5f, -2.0f}, {5.0f, 3.0f, 0.2f});
        const MaterialHandle gray = material(court.screen.resources(), "test:gray", glm::vec3(0.5f), 0.8f);
        showPosed(court.scene, court.screen.resources(), place(court.scene, court.shapes.cube, gray, {OPEN - 2.0f, 0.5f, 3.0f}));
        const Picture frame = court.after(0.0f, snow);
        // Along the roof's edge, so far inside it.
        const auto inside = [&](float in) {
            float light = 0.0f;
            constexpr int STEPS = 8;
            for (int i = 0; i < STEPS; ++i) {
                light += frame.mean(Rect::around(pixelOf(court.scene, court.eye, {ROOFED + 3.5f - in, 0.0f, 0.5f * static_cast<float>(i)}), 2)).y / STEPS;
            }
            return light;
        };
        const float wall = frame.mean(Rect::around(pixelOf(court.scene, court.eye, {OPEN, 1.8f, -1.9f}), 20)).y;
        const float top  = frame.mean(Rect::around(pixelOf(court.scene, court.eye, {OPEN - 2.0f, 1.0f, 3.0f}), 6)).y;
        return std::array{court.floorAt(frame, OPEN, 3.0f).y, wall, inside(0.2f), inside(1.2f), inside(1.8f), top};
    };
    const auto bare  = left(0.0f);
    const auto white = left(1.0f);
    const auto lighter = [&](size_t place) { return white[place] - bare[place]; };
    const float figure = darker(white[5], bare[5]);
    std::printf("  lighter by %.0f in the open and %.0f on the wall, and by %.0f, %.0f and %.0f farther and farther under the roof, and a figure darker by %.2f\n", lighter(0), lighter(1), lighter(2), lighter(3), lighter(4), figure);
    CHECK(lighter(0) > 60.0f);
    CHECK(lighter(1) < 0.1f * lighter(0));
    CHECK(lighter(3) < 0.75f * lighter(2));
    CHECK(lighter(4) < 0.05f * lighter(0));
    CHECK(std::abs(figure) < STRAYS);
}

TEST("deep snow stands up a wall and buries what is low, on the ground and on a table, and lies neither on a post, which is too small for it, nor in the air between a bench's back and a wall, nor under a roof nor on water") {
    struct Seen { float low, high, roofed, buried, onTable, overPost, behindBack, water; };
    const auto with = [](float deep) {
        Court court(0.05f);
        const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
        for (const float x : {OPEN, ROOFED}) court.stand(dark, {x, 1.5f, -2.0f}, {5.0f, 3.0f, 0.2f});
        court.stand(dark, {OPEN - 2.0f, 0.75f, 4.5f}, {0.9f, 0.04f, 0.9f});
        court.stand(dark, {OPEN - 2.0f, 0.97f, 4.4f}, {0.3f, 0.4f, 0.2f});
        court.stand(dark, {OPEN + 1.5f, 0.1f, 2.5f}, {0.4f, 0.2f, 0.4f});
        court.stand(dark, {OPEN - 1.0f, 0.75f, 2.5f}, {0.2f, 1.5f, 0.2f});
        court.stand(dark, {OPEN + 1.5f, 0.6f, -1.65f}, {1.2f, 1.2f, 0.06f});
        const EntityId pond = place(court.scene, court.screen.resources().add(engineShape(EngineShapes::PLANE), "test:plane"), dark, {OPEN, 0.02f, 5.5f}, {2.5f, 1.0f, 2.5f});
        court.scene.add(pond, Water{});
        court.scene.environment().weather.snowDepth = deep;
        const Picture frame = court.after(0.0f, 0.0f);
        const auto at = [&](const glm::vec3& world) { return frame.mean(Rect::around(pixelOf(court.scene, court.eye, world), 3)).y; };
        return Seen{
            at({OPEN, 0.2f, -1.9f}), at({OPEN, 1.0f, -1.9f}), at({ROOFED, 0.2f, -1.9f}),
            at({OPEN + 1.5f, 0.1f, 2.7f}), at({OPEN - 2.0f, 0.97f, 4.5f}), at({OPEN - 1.0f, 1.65f, 2.5f}),
            at({OPEN + 1.5f, 1.4f, -1.7f}), at({OPEN, 0.02f, 5.0f})
        };
    };
    const Seen bare = with(0.0f);
    const Seen deep = with(0.5f);
    std::printf(
        "  lighter by %.0f and %.0f on the wall, %.0f under the roof, %.0f on what is low, %.0f on what lies on the table, %.0f over the post, %.0f behind the bench's back and %.0f on the water\n",
        deep.low - bare.low, deep.high - bare.high, deep.roofed - bare.roofed, deep.buried - bare.buried, deep.onTable - bare.onTable, deep.overPost - bare.overPost, deep.behindBack - bare.behindBack, deep.water - bare.water
    );
    CHECK(deep.low - bare.low > 60.0f);
    CHECK(deep.buried - bare.buried > 60.0f);
    CHECK(deep.onTable - bare.onTable > 60.0f);
    CHECK(deep.high - bare.high < 20.0f);
    CHECK(std::abs(deep.roofed - bare.roofed) < 20.0f);
    CHECK(std::abs(deep.overPost - bare.overPost) < 20.0f);
    CHECK(std::abs(deep.behindBack - bare.behindBack) < 20.0f);
    CHECK(std::abs(deep.water - bare.water) < 20.0f);
}

TEST("a narrow thing carries its cap of deep snow from afar too, as light toward the eye as the snow on the ground") {
    Court court(0.05f);
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    court.stand(dark, {OPEN, 1.5f, -2.0f}, {5.0f, 3.0f, 0.2f});
    // So far off the snow hangs on corners 0.4 m apart, and each of these stands otherwise to them: the one in the middle has its only one 2 cm from the edge that faces away.
    constexpr float HIGH = 1.1f;
    constexpr glm::vec3 POSTS[] = {{-1.9f, 0.15f, 0.6f}, {-1.0f, 0.1f, 0.5f}, {0.0f, 0.18f, 0.4f}, {0.9f, -0.1f, 0.5f}, {1.75f, 0.2f, 0.6f}};  // Their middles on X and Z, and how wide they are.
    for (const glm::vec3& post : POSTS) court.stand(dark, {OPEN + post.x, 0.5f * HIGH, post.y}, {post.z, HIGH, post.z});
    Environment& environment = court.scene.environment();
    environment.weather.clouds    = 0.0f;
    environment.weather.snowDepth = 0.35f;
    environment.sky.sunAzimuth    = 20.0f;  // Behind the eye, so that what faces the wrong way is dark.
    environment.sky.sunElevation  = 35.0f;
    addSun(court.scene);
    court.scene.get<Camera>(court.eye).fovY = glm::radians(12.0f);
    Transform& pose = court.scene.get<Transform>(court.eye);
    pose.position = {OPEN, 1.7f, 15.0f};
    pose.rotation = glm::quatLookAt(glm::normalize(glm::vec3(OPEN, 1.0f, 0.0f) - pose.position), glm::vec3(0.0f, 1.0f, 0.0f));

    const Picture frame = court.after(0.0f, 0.0f);
    const auto at = [&](const glm::vec3& world) { return frame.mean(Rect::around(pixelOf(court.scene, court.eye, world), 1)).y; };
    const float ground = at({OPEN, 0.35f, 2.0f});
    std::printf("  the snow on the ground %.0f, the wall behind %.0f, the caps", ground, at({OPEN + 0.45f, 1.4f, -1.9f}));
    float least = ground;
    for (const glm::vec3& post : POSTS) {
        const float cap = at({OPEN + post.x, HIGH + 0.05f, post.y + 0.5f * post.z - 0.03f});
        least = std::min(least, cap);
        std::printf(" %.0f", cap);
    }
    std::printf("\n");
    CHECK(least > 0.7f * ground);
}

TEST("the snow on a stack of hollow crates close behind another is whole from afar, though snow lies in the crates and between them too") {
    Court court(0.05f);
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    court.stand(dark, {OPEN, 2.5f, 4.0f}, {9.0f, 5.0f, 0.2f});
    constexpr float SIDE = 0.66f, HIGH = 0.56f, BOARD = 0.04f, ASIDE = 0.3f;
    const auto crate = [&](const glm::vec3& foot) {
        for (const float at : {0.5f * BOARD, HIGH - 0.5f * BOARD}) court.stand(dark, foot + glm::vec3(0.0f, at, 0.0f), {SIDE, BOARD, SIDE});
        for (const float side : {-0.5f, 0.5f}) {
            const float out = side * (SIDE - BOARD);
            court.stand(dark, foot + glm::vec3(out, 0.5f * HIGH, 0.0f), {BOARD, HIGH, SIDE});
            court.stand(dark, foot + glm::vec3(0.0f, 0.5f * HIGH, out), {SIDE, HIGH, BOARD});
        }
    };
    // So far off the snow hangs on corners 0.2 m apart, and each pair of stacks stands otherwise to them.
    constexpr int PAIRS = 5;
    const auto middle = [](int pair) { return OPEN - 2.48f + 1.24f * static_cast<float>(pair); };
    for (int pair = 0; pair < PAIRS; ++pair) {
        const float z = 1.0f - 0.04f * static_cast<float>(pair);
        for (int i = 0; i < 2; ++i) crate({middle(pair), HIGH * static_cast<float>(i), z});
        for (int i = 0; i < 3; ++i) crate({middle(pair) + ASIDE, HIGH * static_cast<float>(i), z + SIDE + 0.02f});
    }
    court.scene.environment().weather.snowDepth = 0.35f;
    court.scene.get<Camera>(court.eye).fovY = glm::radians(24.0f);
    Transform& pose = court.scene.get<Transform>(court.eye);
    pose.position = {OPEN, 1.7f, -8.0f};
    // Along +Z: a cell counts its corners from there, so its last ones carry the stack behind.
    pose.rotation = glm::quatLookAt(glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 1.0f, 0.0f));

    const Picture frame = court.after(0.0f, 0.0f);
    // Each column of a cap a hand over its lid, but for the round rim at its two ends. X runs to the left.
    int torn = 0;
    for (int pair = 0; pair < PAIRS; ++pair) {
        for (const glm::vec3& lid : {glm::vec3(0.0f, 2.0f * HIGH, 0.7f), glm::vec3(ASIDE, 3.0f * HIGH, 1.4f)}) {
            const auto pixel = [&](float x) { return glm::uvec2(pixelOf(court.scene, court.eye, lid + glm::vec3(middle(pair) + x, 0.1f, 0.0f))); };
            for (glm::uvec2 at = pixel(0.22f); at.x < pixel(-0.22f).x; ++at.x) torn += frame.at(at.x, at.y).y < 90.0f;
        }
    }
    std::printf("  %d columns of a cap are torn\n", torn);
    CHECK(torn == 0);
}

TEST("as deep snow comes to lie, its surface fades in over the whitened ground, and does not come in one step") {
    Court court(0.05f);
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    // Slats, between which the ground shows until a surface closes over them.
    for (float x = -3.0f; x < 3.0f; x += 0.14f) court.stand(dark, {OPEN + x, 0.4f, 0.0f}, {0.1f, 0.04f, 4.0f});
    court.lookDown();
    WeatherSettings& weather = court.scene.environment().weather;
    weather.snow = 1.0f;
    std::vector<Picture> seen;
    // The ground is white already, and what lies on it grows by a millimeter a frame.
    court.screen.play(26, [&](int frame) {
        if (frame == 1) {
            weather.snow      = 0.0f;
            weather.snowDepth = 1.0f;
        }
        if (frame > 2) seen.push_back(court.screen.picture());
    }, 6);
    const float all = meanApart(seen.front(), seen.back());
    float most = 0.0f;
    for (size_t i = 1; i < seen.size(); ++i) most = std::max(most, meanApart(seen[i - 1], seen[i]));
    std::printf("  %.1f apart in all, and by %.1f at the most from one frame to the next\n", all, most);
    CHECK(all > 1.0f);
    CHECK(most < 0.4f * all);
}

TEST("deep snow that begins in play lies without a hole on the ground and on all that stands there, once the renderer rests") {
    Court court(0.05f);
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    // Straight from above, so that only what faces up shows.
    const glm::vec3 middle(OPEN + 2.0f, 0.0f, 0.0f);
    Transform& pose = court.scene.get<Transform>(court.eye);
    pose.position = middle + glm::vec3(0.0f, 9.0f, 0.0f);
    pose.rotation = glm::quatLookAt(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    Camera& lens = court.scene.get<Camera>(court.eye);
    lens.projection  = ProjectionType::Orthographic;
    lens.orthoHeight = 2.4f;

    const auto stand = [&](const glm::vec3& at, const glm::vec3& size) { court.stand(dark, middle + at, size); };
    // A wall with steps before it, none of which casts a shadow.
    stand({-2.5f, 1.0f, -1.6f}, {3.0f, 2.0f, 0.2f});
    for (int i = 0; i < 3; ++i) {
        const float high = 0.17f * static_cast<float>(3 - i);
        const EntityId step = place(court.scene, court.shapes.cube, dark, middle + glm::vec3(-2.5f, 0.5f * high, -1.35f + 0.3f * static_cast<float>(i)), {1.2f, high, 0.3f});
        court.scene.get<Mesh>(step).castShadows = false;
    }
    // A table of slats, and a chair whose seat the snow buries.
    for (int i = 0; i < 7; ++i) stand({-0.4f + 0.14f * static_cast<float>(i), 0.75f, 1.2f}, {0.1f, 0.04f, 0.8f});
    stand({1.2f, 0.4f, 1.2f}, {0.45f, 0.06f, 0.45f});
    stand({1.45f, 0.5f, 1.2f}, {0.06f, 1.0f, 0.45f});
    // An awning over the half of a planter.
    stand({2.6f, 2.4f, -1.2f}, {2.4f, 0.06f, 1.4f});
    stand({2.6f, 0.2f, -0.5f}, {1.0f, 0.4f, 0.5f});

    WeatherSettings& weather = court.scene.environment().weather;
    Picture bare, white;
    playThrough(court.screen, {
        // All of it at once, as a frozen world takes the new weather whole.
        {[&] { bare = court.screen.picture(); weather.snowDepth = 0.5f; court.screen.freezeUntilReady(); }},
        {[&] { white = court.screen.picture(); }}
    }, 1);
    const float all = white.mean().y;
    float darkest = 255.0f;
    int holes = 0;
    for (uint32_t y = 0; y < HEIGHT; ++y) {
        for (uint32_t x = 0; x < WIDTH; ++x) {
            const float light = white.at(x, y).y;
            darkest = std::min(darkest, light);
            holes += light < 0.6f * all;
        }
    }
    std::printf("  %.0f bare and %.0f white, %.0f at the darkest, %d pixels of a hole\n", bare.mean().y, all, darkest, holes);
    CHECK(all > bare.mean().y + 100.0f);
    CHECK(holes == 0);
}

TEST("deep snow lies up against a house and comes in at its door, and goes neither through its walls nor over the floor far in, though the house may move") {
    Court court(0.05f, true);
    const MaterialHandle red = material(court.screen.resources(), "test:red", {0.5f, 0.05f, 0.05f}, 0.8f);
    // A room of 4 by 3 m whose door is in the wall at z = 0, and beside the door an awning over the half of a planter.
    const float middle = OPEN + 3.0f;
    const auto stand = [&](const glm::vec3& at, const glm::vec3& size) { court.stand(red, glm::vec3(middle, 0.0f, 0.0f) + at, size); };
    for (const float side : {-1.0f, 1.0f}) {
        stand({side * 1.9f, 1.3f, -1.5f}, {0.2f, 2.6f, 3.2f});
        stand({side * 1.3f, 1.3f, 0.0f}, {1.4f, 2.6f, 0.2f});
    }
    stand({0.0f, 1.3f, -3.0f}, {4.0f, 2.6f, 0.2f});
    stand({0.0f, 2.7f, -1.5f}, {4.4f, 0.2f, 3.6f});
    stand({3.4f, 2.4f, 0.6f}, {2.4f, 0.06f, 1.4f});
    stand({3.4f, 0.2f, 1.3f}, {1.0f, 0.4f, 0.5f});
    court.scene.environment().weather.snowDepth = 0.5f;

    // Each looks from one place at another, and says how much of what is seen there between two places is bare floor, the one thing that is neither white nor red.
    struct Look { glm::vec3 eye, at, one, other; };
    const auto standAt = [&](const Look& look) {
        Transform& pose = court.scene.get<Transform>(court.eye);
        pose.position = glm::vec3(middle, 0.0f, 0.0f) + look.eye;
        pose.rotation = glm::quatLookAt(glm::normalize(look.at - look.eye), glm::vec3(0.0f, 1.0f, 0.0f));
    };
    const glm::vec3 inside(0.0f, 1.6f, -2.7f), before(0.0f, 1.6f, 4.0f), aside(3.4f, 1.6f, 4.0f);
    const std::array<Look, 7> looks{{
        {inside, {0.0f, 0.3f, 0.0f}, {-0.55f, 0.5f, -0.1f}, {0.55f, 0.0f, -0.1f}},      // the doorway, from jamb to jamb
        {inside, {0.0f, 0.3f, 0.0f}, {-1.7f, 0.0f, -0.12f}, {-0.9f, 0.0f, -0.3f}},      // the foot of the wall beside it
        {inside, {0.0f, 0.3f, 0.0f}, {0.9f, 0.0f, -0.12f}, {1.7f, 0.0f, -0.3f}},
        {inside, {0.0f, 0.3f, 0.0f}, {-0.5f, 0.0f, -1.2f}, {0.5f, 0.0f, -1.6f}},        // the floor farther in
        {before, {0.0f, 0.5f, 0.0f}, {-2.0f, 0.8f, 0.1f}, {-0.6f, 0.0f, 1.0f}},         // the foot of the wall from outside
        {before, {0.0f, 0.5f, 0.0f}, {0.6f, 0.8f, 0.1f}, {2.0f, 0.0f, 1.0f}},
        {aside, {3.4f, 0.5f, 0.0f}, {2.6f, 0.8f, 1.2f}, {4.2f, 0.0f, 2.0f}}             // round the planter
    }};
    std::vector<std::function<void()>> turns;
    for (const Look& look : looks) turns.push_back([&] { standAt(look); });
    const std::vector<Picture> frames = court.screen.shots(turns);
    REQUIRE(frames.size() == looks.size() + 1);
    std::array<float, looks.size()> bare{};
    for (size_t i = 0; i < looks.size(); ++i) {
        standAt(looks[i]);
        const auto at = [&](const glm::vec3& place) { return glm::uvec2(pixelOf(court.scene, court.eye, glm::vec3(middle, 0.0f, 0.0f) + place)); };
        const glm::uvec2 from = glm::min(at(looks[i].one), at(looks[i].other));
        const glm::uvec2 to   = glm::max(at(looks[i].one), at(looks[i].other)) + 1u;
        int floor = 0;
        for (uint32_t y = from.y; y < to.y; ++y) {
            for (uint32_t x = from.x; x < to.x; ++x) {
                const glm::vec3 seen = frames[i + 1].at(x, y);
                floor += seen.x < 100.0f && seen.x - seen.y < 20.0f;
            }
        }
        bare[i] = static_cast<float>(floor) / static_cast<float>((to.x - from.x) * (to.y - from.y));
    }
    std::printf(
        "  bare floor in the doorway %.3f, beside it %.2f and %.2f, farther in %.2f; outside by the walls %.3f and %.3f, round the planter %.3f\n",
        bare[0], bare[1], bare[2], bare[3], bare[4], bare[5], bare[6]
    );
    CHECK(bare[0] == 0.0f);
    for (const size_t in : {1u, 2u, 3u}) CHECK(bare[in] == 1.0f);
    for (const size_t out : {4u, 5u, 6u}) CHECK(bare[out] == 0.0f);
}

TEST("no deep snow slides through a thin wall, however far off the wall stands and however it is turned") {
    constexpr float THIN = 0.1f, HIGH = 2.6f, WIDE = 6.0f, LONG = 14.0f;
    const glm::vec3 middle(OPEN + 5.5f, 0.5f * HIGH, 0.0f), up(0.0f, 1.0f, 0.0f);
    for (const float degrees : {0.0f, 30.0f}) {
        Court court(0.05f);
        const MaterialHandle red = material(court.screen.resources(), "test:red", {0.5f, 0.05f, 0.05f}, 0.8f);
        const glm::quat turn = glm::angleAxis(glm::radians(degrees), up);
        const auto stand = [&](const glm::vec3& at, const glm::vec3& size) { place(court.scene, court.shapes.cube, red, middle + turn * at, size, turn); };
        // A closed room, with the eye at its near end. The farther off a wall is, the farther apart stand the places between which the snow slides.
        for (const float side : {-0.5f, 0.5f}) {
            stand({side * WIDE, 0.0f, 0.0f}, {THIN, HIGH, LONG + THIN});
            stand({0.0f, 0.0f, side * LONG}, {WIDE + THIN, HIGH, THIN});
        }
        stand({0.0f, 0.5f * HIGH, 0.0f}, {WIDE + 2.0f * THIN, THIN, LONG + 2.0f * THIN});
        court.scene.environment().weather.snowDepth = 1.0f;
        Transform& pose = court.scene.get<Transform>(court.eye);
        pose.position = middle + turn * glm::vec3(0.0f, 0.3f, 0.5f * LONG - 0.5f);
        pose.rotation = turn * glm::quatLookAt(glm::normalize(glm::vec3(0.0f, -0.1f, -1.0f)), up);

        const Picture frame = court.after(0.0f, 0.0f);
        int white = 0;
        for (uint32_t y = 0; y < frame.height; ++y) {
            for (uint32_t x = 0; x < frame.width; ++x) white += frame.at(x, y).y > 100.0f;
        }
        std::printf("  %d white pixels in the closed room that is turned by %.0f degrees\n", white, degrees);
        // The map holds the snow in steps as wide as this wall, so a fleck of it may show at one.
        CHECK(static_cast<float>(white) < 0.002f * static_cast<float>(frame.width * frame.height));
    }
}

TEST("ice covers a pond in patches, then whole, and hides its water, under a roof too, and rain darkens it") {
    struct Pond { glm::vec3 color; float unfrozen; };  // On average over it, and the share of it that shows its water.
    struct Seen { Pond open, roofed; };
    Court court(0.05f);
    const MaterialHandle blue = material(court.screen.resources(), "test:water", glm::vec3(0.0f, 0.0f, 0.4f), 0.8f);
    const MeshHandle surface  = court.screen.resources().add(engineShape(EngineShapes::PLANE), "test:plane");
    for (const float x : {OPEN, ROOFED}) {
        const EntityId pond = place(court.scene, surface, blue, {x, 0.02f, 3.0f}, {5.0f, 1.0f, 5.0f});
        court.scene.add(pond, Water{});
    }
    const auto seen = [&] {
        const Picture frame = court.screen.picture();
        const auto look = [&](float middle) {
            glm::vec3 sum(0.0f);
            int unfrozen = 0, places = 0;
            for (float x = -2.3f; x < 2.4f; x += 0.1f) {
                for (float z = 0.7f; z < 5.4f; z += 0.1f) {
                    const glm::uvec2 pixel(pixelOf(court.scene, court.eye, {middle + x, 0.02f, z}));
                    if (pixel.x >= WIDTH) continue;
                    const glm::vec3 color = frame.at(pixel.x, pixel.y);
                    sum += color;
                    // Its water has blue alone. The bluest ice has 0.7 as much red.
                    unfrozen += color.x < 0.5f * color.z;
                    ++places;
                }
            }
            return Pond{sum / static_cast<float>(places), static_cast<float>(unfrozen) / static_cast<float>(places)};
        };
        return Seen{look(OPEN), look(ROOFED)};
    };
    WeatherSettings& weather = court.scene.environment().weather;
    // A frozen world takes the new weather whole.
    const auto freeze = [&](float ice, float rain = 0.0f) {
        weather.ice  = ice;
        weather.rain = rain;
        court.screen.freezeUntilReady();
    };
    weather.ice = 0.001f;  // As it begins to freeze.
    Seen water{}, nearly{}, closed{}, thick{}, soaked{};
    playThrough(court.screen, {
        {[&] { water = seen(); freeze(0.4f); }},
        {[&] { nearly = seen(); freeze(0.5f); }},
        {[&] { closed = seen(); freeze(1.0f); }},
        {[&] { thick = seen(); freeze(1.0f, 0.2f); }},
        // Seen in air that is clear again.
        {[&] { weather.rain = 0.0f; }, 3, false},
        {[&] { soaked = seen(); }}
    }, 1);
    std::printf(
        "  red and blue in the open: %.0f %.0f open, %.0f %.0f closed, %.0f %.0f thick, and %.0f red in rain; under the roof: %.0f, %.0f and %.0f red\n",
        water.open.color.x, water.open.color.z, closed.open.color.x, closed.open.color.z, thick.open.color.x, thick.open.color.z, soaked.open.color.x,
        water.roofed.color.x, closed.roofed.color.x, thick.roofed.color.x
    );
    std::printf("  %.2f of it is water at first, %.2f before it closes and %.2f then\n", water.open.unfrozen, nearly.open.unfrozen, closed.open.unfrozen);
    CHECK(water.open.unfrozen == 1.0f);
    CHECK(water.roofed.unfrozen == 1.0f);
    // It closes at 0.5, so a fifth of it is not frozen at 0.4. Half of that may lie under the soft edges of the ice.
    CHECK(nearly.open.unfrozen > 0.1f);
    CHECK(closed.open.unfrozen == 0.0f);
    CHECK(thick.open.color.x > closed.open.color.x);
    CHECK(thick.roofed.color.x > water.roofed.color.x + 10.0f);
    CHECK(water.open.color.z - water.open.color.x > 2.0f * (thick.open.color.z - thick.open.color.x));
    // The rain fills its frost, though the sky that lies in the film on it makes up for some of that.
    CHECK(darker(soaked.open.color.x, thick.open.color.x) > STRAYS);
}

TEST("what moves leaves a track in deep snow where it stood and none where it was over it, which lasts until the wind has filled it") {
    Court court(0.05f);
    court.lookDown();
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    const EntityId stands = place(court.scene, court.shapes.cube, dark, {OPEN, 0.4f, 0.0f}, glm::vec3(0.8f));
    const EntityId hovers = place(court.scene, court.shapes.cube, dark, {OPEN + 2.0f, 1.2f, 0.0f}, glm::vec3(0.8f));
    WeatherSettings& weather = court.scene.environment().weather;
    weather.snowDepth = 0.3f;
    weather.gusts     = 0.0f;
    const float calm = weather.windSpeed;

    // How light the snow is that nothing came near, that under what hovered, and in the track of what stood, on both sides of the line where the map wraps.
    struct Seen { float untouched, under; glm::vec2 stood; };
    const auto look = [&] {
        const Picture frame = court.screen.picture();
        const auto at = [&](float x, float z, int radius) { return frame.mean(Rect::around(pixelOf(court.scene, court.eye, {x, 0.05f, z}), radius)).y; };
        return Seen{at(OPEN - 2.0f, 0.0f, 20), at(OPEN + 2.0f, 0.0f, 2), {at(OPEN, -0.2f, 2), at(OPEN, 0.1f, 2)}};
    };
    const auto shift = [&](EntityId id, float by) { court.scene.get<Transform>(id).position.x += by; };
    // All of it goes and comes at once, as a frozen world takes the new weather whole.
    const auto lie = [&](float deep) {
        weather.snowDepth = deep;
        court.screen.freezeUntilReady();
    };
    Seen fresh{}, kept{}, filled{}, anew{};
    playThrough(court.screen, {
        {[&] { shift(stands, 100.0f); shift(hovers, 100.0f); }},
        {[&] { fresh = look(); shift(court.eye, 10.0f); }},
        {[&] { shift(court.eye, -10.0f); }},
        {[&] { kept = look(); weather.windSpeed = 30.0f; }, 54},
        {[&] { weather.windSpeed = calm; }},
        {[&] { filled = look(); shift(stands, -100.0f); }},
        {[&] { shift(stands, 100.0f); }},
        {[&] { lie(0.0f); }},
        {[&] { lie(0.3f); }},
        {[&] { anew = look(); }}
    }, 50);
    std::printf(
        "  the snow %.0f, %.0f and %.0f where something stood and %.0f under what hovered; %.0f and %.0f once the eye was away; %.0f and %.0f after a gale; %.0f and %.0f in new snow\n",
        fresh.untouched, fresh.stood.x, fresh.stood.y, fresh.under, kept.stood.x, kept.stood.y, filled.stood.x, filled.stood.y, anew.stood.x, anew.stood.y
    );
    constexpr float HEAPS = 6.0f;  // Its heaps make a small place of untouched snow so much lighter or darker than the mean of it.
    CHECK(std::abs(fresh.under - fresh.untouched) < HEAPS);
    for (const int side : {0, 1}) {
        CHECK(fresh.stood[side] < fresh.untouched - 2.0f * HEAPS);
        CHECK(std::abs(kept.stood[side] - fresh.stood[side]) < 2.0f);
        CHECK(std::abs(filled.stood[side] - filled.untouched) < HEAPS);
        CHECK(std::abs(anew.stood[side] - anew.untouched) < HEAPS);
    }
}

TEST("the snow on a thing goes with it when it is destroyed, or when it moves on, where it does not come back, and what settles or stands beside it keeps its own") {
    Court court(0.05f);
    court.standRedWalls();
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    Transform& pose = court.scene.get<Transform>(court.eye);
    pose.position = {OPEN, 1.0f, 5.0f};
    pose.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    court.scene.environment().weather.snowDepth = 0.3f;
    // Before the red wall, and made after all else: the last one takes the place of one that goes in the list of the meshes.
    constexpr float APART = 0.55f;
    const auto stand = [&](float x) { return place(court.scene, court.shapes.cube, dark, {OPEN + x, 0.4f, 0.0f}, {0.4f, 0.8f, 0.4f}); };
    const EntityId first = stand(-APART), second = stand(0.0f), third = stand(APART);

    // How red the wall is behind the snow over each place, where that does not hide it. On so narrow a thing it lies some 12 cm high.
    const auto look = [&] {
        const Picture frame = court.screen.picture();
        const auto at = [&](float x) { return redness(frame.mean(Rect::around(pixelOf(court.scene, court.eye, {OPEN + x, 0.88f, 0.0f}), 1))); };
        return glm::vec3(at(-APART), at(0.0f), at(APART));
    };
    const auto shift = [&](float by) { court.scene.get<Transform>(second).position.x += by; };
    constexpr int RESTED = 60;  // Frames of 0.05 s, so a second more than what comes to rest is without snow.
    glm::vec3 all{}, two{}, one{}, settled{}, halted{};
    playThrough(court.screen, {
        {[&] { all = look(); court.scene.destroyEntity(third); }},
        {[&] { two = look(); court.scene.destroyEntity(first); }},
        {[&] { one = look(); shift(0.05f); }, RESTED},
        {[&] { settled = look(); shift(APART); }, RESTED},
        {[&] { halted = look(); }}
    }, 3);
    std::printf(
        "  red behind each of the three: %.0f %.0f %.0f, without the last %.0f %.0f %.0f, without the first %.0f %.0f, the one left settled %.0f, and moved on %.0f\n",
        all.x, all.y, all.z, two.x, two.y, two.z, one.x, one.y, settled.y, halted.z
    );
    const float wall = std::min({two.z, one.x, halted.z});
    CHECK(wall > MIRRORS);
    // The snow before it is lit by it.
    CHECK(std::max({all.x, all.y, all.z, two.x, two.y, one.y, settled.y}) < 0.5f * wall);
}

TEST("a gate keeps the snow out of what is behind it, and does so again once it was open and is shut") {
    Court court(0.05f, true);
    // Across the front of the roofed place, just under the edge of its roof, seen from within.
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    const EntityId gate = place(court.scene, court.shapes.cube, dark, {ROOFED, 1.2f, 5.9f}, {7.0f, 2.4f, 0.1f});
    const glm::vec3 behind(ROOFED, 0.0f, 5.2f);
    Transform& pose = court.scene.get<Transform>(court.eye);
    pose.position = {ROOFED, 1.7f, 1.0f};
    pose.rotation = glm::quatLookAt(glm::normalize(behind - pose.position), glm::vec3(0.0f, 1.0f, 0.0f));
    court.scene.environment().weather.snowDepth = 0.3f;

    const auto look  = [&] { return court.floorAt(court.screen.picture(), behind.x, behind.z).y; };
    const auto slide = [&](float by) { court.scene.get<Transform>(gate).position.x += by; };
    constexpr float ASIDE = 9.0f;
    constexpr int RESTED = 60;  // Frames of 0.05 s, so a second more than what comes to rest needs to count again.
    float shut = 0.0f, open = 0.0f, again = 0.0f;
    playThrough(court.screen, {
        {[&] { shut = look(); slide(ASIDE); }, RESTED},
        {[&] { open = look(); slide(-ASIDE); }, RESTED},
        {[&] { again = look(); }}
    }, 3);
    std::printf("  the ground behind it is as bright as %.0f, %.0f with the gate open and %.0f with it shut again\n", shut, open, again);
    CHECK(open > 2.0f * shut);
    CHECK_NEAR(again, shut, 8.0f);
}

TEST("deep snow stands still in the world: where the eye has walked to or comes down to from high up lies the snow that it would have begun with, and where it leaps to, two frames later") {
    const auto standIn = [](Court& court) {
        const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
        court.stand(dark, {OPEN, 1.5f, -2.0f}, {5.0f, 3.0f, 0.2f});
        court.stand(dark, {OPEN - 2.0f, 0.75f, 4.5f}, {0.9f, 0.04f, 0.9f});
        const glm::quat turned = glm::angleAxis(0.4f, glm::vec3(0.0f, 1.0f, 0.0f));
        for (int i = 0; i < 4; ++i) place(court.scene, court.shapes.cube, dark, {-3.0f + 1.7f * static_cast<float>(i), 0.3f, 2.0f - 1.5f * static_cast<float>(i)}, glm::vec3(0.6f), turned);
        court.scene.environment().weather.snowDepth = 0.4f;
    };
    const auto shift = [](Court& court, float by) { court.scene.get<Transform>(court.eye).position.x += by; };
    const auto rise  = [](Court& court, float by) { court.scene.get<Transform>(court.eye).position.y += by; };
    Picture begun, walked, leapt, landed;
    {
        Court court(0.05f);
        standIn(court);
        playThrough(court.screen, {{[&] { begun = court.screen.picture(); }}}, 1);
    }
    {
        constexpr float HIGH = 1000.0f;
        Court court(0.05f);
        standIn(court);
        rise(court, HIGH);
        playThrough(court.screen, {{[&] { rise(court, -HIGH); }}, {[&] { landed = court.screen.picture(); }}}, 1);
    }
    Court court(0.05f);
    standIn(court);
    constexpr int   STRIDES = 8;
    constexpr float STRIDE  = 1.5f;
    constexpr float LEAP    = 200.0f;
    shift(court, -STRIDES * STRIDE);
    std::vector<Step> steps(STRIDES, Step{[&] { shift(court, STRIDE); }});
    steps.push_back({[&] { walked = court.screen.picture(); shift(court, -LEAP); }});
    steps.push_back({[&] { shift(court, LEAP); }, 2, false});
    steps.push_back({[&] { leapt = court.screen.picture(); }});
    playThrough(court.screen, steps, 1);
    // What is farther off comes in the frames after that.
    constexpr float NEAR_BY = 12.0f;
    const auto row = static_cast<uint32_t>(pixelOf(court.scene, court.eye, court.scene.get<Transform>(court.eye).position * glm::vec3(1.0f, 0.0f, 1.0f) - glm::vec3(0.0f, 0.0f, NEAR_BY)).y);
    const float byWalk = differing(begun, walked, 4);
    const float byLeap = differing(begun, leapt, 4, {0, row, WIDTH, HEIGHT});
    const float byFall = differing(begun, landed, 4);
    std::printf("  %.5f of the picture is another after a walk, %.5f after a way down, and %.5f of what is near after a leap\n", byWalk, byFall, byLeap);
    CHECK(byWalk < SAME_SHARE);
    CHECK(byFall < SAME_SHARE);
    CHECK(byLeap < SAME_SHARE);
}

TEST("a foot that stands in deep snow leaves a print, and one that swings through it hardly a mark") {
    Court court(0.05f);
    court.lookDown();
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    const EntityId foot = place(court.scene, court.shapes.cube, dark, {OPEN, 0.4f, 0.0f}, glm::vec3(0.8f));
    showPosed(court.scene, court.screen.resources(), foot);
    court.scene.environment().weather.snowDepth = 0.3f;
    Picture left;
    // Of 0.05 s each.
    court.screen.play(18, [&](int frame) {
        Transform& pose = court.scene.get<Transform>(foot);
        if (frame == 12) pose.position.x = OPEN + 2.0f;
        if (frame == 13) pose.position.x = 100.0f;
        if (frame == 18) left = court.screen.picture();
    }, 3);
    const auto at = [&](float x) { return left.mean(Rect::around(pixelOf(court.scene, court.eye, {x, 0.05f, 0.0f}), 4)).y; };
    const float snow = at(OPEN - 2.0f), stood = at(OPEN), swung = at(OPEN + 2.0f);
    std::printf("  the snow %.0f, %.0f where it stood and %.0f where it swung through\n", snow, stood, swung);
    CHECK(stood < snow - 8.0f);
    CHECK(swung > snow - 4.0f);
}

TEST("flakes fall before a dark wall, and hide some of it") {
    Court court(0.05f);
    const MaterialHandle dark = material(court.screen.resources(), "test:dark", glm::vec3(0.05f), 0.8f);
    court.stand(dark, {OPEN, 1.5f, -2.0f}, {5.0f, 3.0f, 0.2f});
    court.scene.environment().weather.snow = 0.3f;
    const std::vector<Picture> frames = court.shots({[] {}, [] {}});
    REQUIRE(frames.size() == 3u);
    const float moving = differing(frames[1], frames[2], 20, Rect::around(pixelOf(court.scene, court.eye, {OPEN, 1.8f, -1.9f}), 20));
    std::printf("  on %.3f of the wall\n", moving);
    CHECK(moving > 0.01f);
    CHECK(moving < 0.5f);
}

namespace {

// Checks that rain comes neither into a house that the wind drives it onto nor out of its other side.
void blowOntoHouse(bool movable, float windSpeed) {
    Court court(0.05f, movable);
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
    WeatherSettings& weather = court.scene.environment().weather;
    weather.rain          = 1.0f;
    weather.windSpeed     = windSpeed;
    weather.windDirection = 90.0f;
    weather.gusts         = 0.0f;
    standAt(13.0f);
    const std::vector<Picture> frames = court.shots({
        [] {},
        [&] { standAt(9.4f); },
        [&] { standAt(16.6f); }
    });
    REQUIRE(frames.size() == 4u);
    // Of the wall before the eye: a meter of it beside the house, under the height from which the wind closes again behind it.
    const auto besideHouse = [&](float x) {
        standAt(x);
        const Rect high = Rect::around(pixelOf(court.scene, court.eye, {x - 0.3f, 4.0f, -2.9f}), 1);
        const Rect low  = Rect::around(pixelOf(court.scene, court.eye, {x + 0.4f, 1.0f, -2.9f}), 1);
        return Rect{high.x0, high.y0, low.x1, low.y1};
    };
    const float inside = differing(frames[0], frames[1], 2);
    const float before = streaksOn(frames[2], besideHouse(9.4f));
    const float behind = streaksOn(frames[3], besideHouse(16.6f));
    std::printf("  streaks on %.4f of the picture inside, on %.4f of the wall in the wind and %.4f in the lee\n", inside, before, behind);
    CHECK(inside == 0.0f);
    CHECK(before > 0.02f);
    // The top of the wall it looks at drips down before it.
    CHECK(behind < 0.1f * before);
}

} // namespace

TEST("rain that the wind drives onto a house comes neither into it nor out of its other side") {
    for (const float windSpeed : {14.0f, 30.0f}) blowOntoHouse(false, windSpeed);
}

TEST("rain that the wind drives onto a house that may move comes neither into it nor out of its other side") {
    blowOntoHouse(true, 30.0f);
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
        const std::vector<Picture> frames = court.shots({[] {}, [] {}});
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
    const std::vector<Picture> frames = court.shots({[&] { court.scene.environment().sky.intensity *= 0.3f; }});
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

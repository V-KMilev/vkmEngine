// The clouds: their shade on the ground, the domes that the sky shows them from, and the world under a closed cover.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/shader/compute_shader.h"

#include "asset/gl_spent_textures.h"
#include "core/frame/weather/clouds.h"
#include "core/frame/weather/weather_data.h"
#include "core/frame_job.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/weather_course.h"
#include "frame/gl_weather.h"
#include "gl_backend.h"
#include "offline/gl_clouds.h"
#include "offline/gl_sky.h"

#include "harness/check.h"
#include "render/opengl/arrival.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr uint32_t PICTURE = 720;  // The height of the picture the domes are drawn for, in pixels.

const glm::vec3 TO_SUN = glm::normalize(glm::vec3(0.3f, 0.8f, -0.4f));

// Do all the work @p clouds has, and return its pieces.
int runAll(GLClouds& clouds) {
    int pieces = 0;
    while (const std::optional<FrameJob::Piece> piece = clouds.next()) {
        clouds.run(piece->least);
        ++pieces;
    }
    return pieces;
}

// The share of the sunlight that @p clouds let through in this frame to @p points of the ground: x by their shade, y by the sky over @p eye.
std::vector<glm::vec4> lightNow(
    const std::vector<glm::vec4>& points,
    const Probes& probes,
    const GLClouds& clouds,
    const WeatherData& weather,
    const glm::vec3& eye
) {
    GLWeather block;
    block.update(weather, clouds.shown(), eye, false);
    clouds.bindCover();
    return probes.run("cloud_shade", points, [&](Vkm::OpenGL::ComputeShader& shader) {
        shader.setUniform3fv("u_toSun", TO_SUN);
        shader.setUniform3fv("u_eye", eye);
        clouds.set(shader, glm::vec3(1.0f), true);
    });
}

// As lightNow() has it in the frame that a new dome of the clouds of @p weather begins to show.
std::vector<glm::vec4> lightOn(
    const std::vector<glm::vec4>& points,
    const Probes& probes,
    GLClouds& clouds,
    const WeatherData& weather,
    const glm::vec3& eye
) {
    GLSpentTextures spent;
    const auto follow = [&](float seconds) {
        clouds.follow({weather.clouds, {eye.x, eye.z}, TO_SUN}, PICTURE, seconds, spent);
    };
    follow(60.0f);
    runAll(clouds);
    follow(0.0f);
    return lightNow(points, probes, clouds, weather, eye);
}

// A box on a floor in the afternoon sun, under @p cover, and the eye that sees them and the sky.
EntityId boxInTheSun(Screen& screen, float cover) {
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    const MaterialHandle white = material(screen.resources(), "test:white", glm::vec3(0.7f));
    addFloor(scene, shapes, white);
    place(scene, shapes.cube, white, {0.0f, 1.0f, 0.0f}, {1.0f, 2.0f, 1.0f});
    Environment& env = scene.environment();
    env.sky.sunElevation      = 45.0f;
    env.sky.sunAzimuth        = 90.0f;
    env.weather.clouds        = cover;
    env.weather.changeSeconds = 0.0f;
    addSun(scene);
    return addEye(scene, {0.0f, 3.0f, 9.0f}, {0.0f, 2.5f, 0.0f});
}

// A place in the box's shadow, which the light of the sky alone reaches.
glm::vec3 shadedFloor(const Scene& scene) {
    const glm::vec3 toSun = scene.environment().sunDirection();
    return glm::vec3(0.0f, 1.0f, 0.0f) - toSun / toSun.y;
}

struct Seen {
    float blue;    // How much bluer than red the sky is, as a share.
    float shadow;  // How much darker than the floor the box's shadow is, as a share.
};

Seen look(Scene& scene, EntityId eye, const Picture& frame) {
    const glm::vec3 inside = shadedFloor(scene);
    const glm::vec3 beside = inside + glm::vec3(0.0f, 0.0f, 3.0f);
    const glm::vec3 sky    = frame.mean({0, 0, 60, 40});
    const float shaded = luminance(frame.mean(Rect::around(pixelOf(scene, eye, inside), 2)));
    const float open   = luminance(frame.mean(Rect::around(pixelOf(scene, eye, beside), 2)));
    const Seen seen{1.0f - sky.x / sky.z, 1.0f - shaded / open};
    std::printf("  the sky %.2f bluer than red, the shadow %.2f darker than the floor\n", seen.blue, seen.shadow);
    return seen;
}

// How many pixels of the sky that lies low, down to the row @p ground, stand out of what lies round them: the stars seen there.
int starsLow(const Picture& frame, uint32_t ground) {
    constexpr uint32_t APART = 4;
    const Rect low{APART, 20, WIDTH - APART, ground};
    int stars = 0;
    for (uint32_t y = low.y0; y < low.y1; ++y) {
        for (uint32_t x = low.x0; x < low.x1; ++x) {
            const float beside = std::max(luminance(frame.at(x - APART, y)), luminance(frame.at(x + APART, y)));
            stars += luminance(frame.at(x, y)) > beside + 12.0f;
        }
    }
    return stars;
}

} // namespace

TEST("the clouds let through to the ground, on average over it, the share of the sunlight that what sees no single cloud takes, at every cover") {
    const Probes probes;
    constexpr int ACROSS = 64;
    std::vector<glm::vec4> points;
    for (int i = 0; i < ACROSS * ACROSS; ++i) {
        points.push_back(GLWeather::CLOUD_TILE / ACROSS * glm::vec4(i % ACROSS, 0, i / ACROSS, 0));
    }

    for (const float cover : {0.0f, 0.2f, 0.35f, 0.5f, 0.65f, 0.8f, 0.9f, 1.0f}) {
        GLClouds clouds;
        WeatherData weather;
        weather.clouds.cover  = cover;
        weather.clouds.travel = {-3000.0, 45000.0};
        clouds.follow({weather.clouds, glm::dvec2(0.0), toSun}, PICTURE, 0.0f, spent);
        runAll(clouds);
        block.update(weather, 0.0, glm::vec3(0.0f));
        clouds.bindCover();
        const auto aim = [&](Vkm::OpenGL::ComputeShader& shader) { shader.setUniform3fv("u_toSun", toSun); };
        float sum = 0.0f;
        for (const glm::vec4& read : lightOn(points, probes, clouds, weather, glm::vec3(0.0f))) sum += read.x;
        const float mean = sum / static_cast<float>(points.size());
        std::printf("  a cover of %.2f lets %.3f through, taken as %.3f\n", cover, mean, weather.clouds.sunlight());
        CHECK_NEAR(weather.clouds.sunlight(), mean, 0.03f);
    }
}

TEST("each cloud stands in the sky over its own shade on the ground, which has an edge, also in the frame that a new dome of them begins to show") {
    const Probes probes;
    // Some kilometers of the ground round an eye that is far from the world's middle.
    constexpr int   ACROSS = 32;
    constexpr float APART  = 190.0f;
    const glm::vec3 eye(2600.0f, 0.0f, -1700.0f);
    std::vector<glm::vec4> points;
    for (int i = 0; i < ACROSS * ACROSS; ++i) {
        points.push_back(glm::vec4(eye, 0.0f) + APART * glm::vec4(i % ACROSS - ACROSS / 2, 0, i / ACROSS - ACROSS / 2, 0));
    }

    GLClouds    clouds;
    WeatherData weather;
    weather.clouds.cover  = 0.6f;
    weather.clouds.travel = {-3000.0, 45000.0};
    for (int dome = 0; dome < 2; ++dome) {
        // Where the ground lies in the shade and where in the sun: how much of it, and what the sky over it lets through.
        glm::vec2 shade(0.0f), sun(0.0f);
        for (const glm::vec4& read : lightOn(points, probes, clouds, weather, eye)) {
            if (read.x < 0.4f) shade += glm::vec2(1.0f, read.y);
            if (read.x > 0.9f) sun += glm::vec2(1.0f, read.y);
        }
        const float all = static_cast<float>(points.size());
        std::printf("  %.2f of the ground in the shade, where the sky lets %.2f through, and %.2f in the sun, where it lets %.2f\n", shade.x / all, shade.y / shade.x, sun.x / all, sun.y / sun.x);
        CHECK(shade.x > 0.1f * all);
        CHECK(shade.x + sun.x > 0.92f * all);
        // A shade in the shape of another cloud would let twice as much through as this one does.
        CHECK(shade.y < 0.1f * shade.x);
        CHECK(sun.y > 0.85f * sun.x);
        weather.clouds.travel.x += 100.0;
    }
}

TEST("while the clouds close, the sun goes out on the ground no faster than one sky of them fades into the next") {
    constexpr float FRAME  = 1.0f / 60.0f;
    constexpr int   CLOSES = 240;  // Frames, in which the clear sky closes.
    constexpr int   FADES  = 180;  // And in which the last dome has come.
    constexpr int   ACROSS = 8;
    constexpr float APART  = 150.0f;
    const glm::vec3 eye(0.0f);
    std::vector<glm::vec4> points;
    for (int i = 0; i < ACROSS * ACROSS; ++i) points.push_back(APART * glm::vec4(i % ACROSS, 0, i / ACROSS, 0));

    const Probes    probes;
    GLClouds        clouds;
    GLSpentTextures spent;
    WeatherData     weather;
    std::vector<glm::vec4> last(points.size(), glm::vec4(1.0f));
    float fastest = 0.0f, left = 0.0f;
    for (int frame = 1; frame <= CLOSES + FADES; ++frame) {
        weather.clouds.cover = std::min(static_cast<float>(frame) / CLOSES, 1.0f);
        clouds.follow({weather.clouds, {eye.x, eye.z}, TO_SUN}, PICTURE, FRAME, spent);
        runAll(clouds);
        std::vector<glm::vec4> light = lightNow(points, probes, clouds, weather, eye);
        left = 0.0f;
        for (size_t i = 0; i < light.size(); ++i) {
            fastest = std::max(fastest, std::abs(light[i].x - last[i].x));
            left    = std::max(left, light[i].x);
        }
        last = std::move(light);
    }
    std::printf("  it loses %.3f of its light in one frame at the most, and has %.3f left\n", fastest, left);
    CHECK(fastest < 1.5f * FRAME / GLClouds::FADE_SECONDS);
    CHECK(left == 0.0f);
}

TEST("a dome of clouds is drawn once they have drifted, or their cover or the light on them has changed, and none while they rest") {
    const Probes    probes;
    GLClouds        clouds;
    GLSpentTextures spent;
    CloudSky        sky;
    // Whether the sky as it is now asks for another dome, which is then drawn and has faded in.
    const auto draws = [&] {
        clouds.follow(sky, PICTURE, 0.0f, spent);
        const bool drawn = runAll(clouds) > 0;
        for (int frame = 0; frame < 2; ++frame) clouds.follow(sky, PICTURE, 60.0f, spent);
        return drawn;
    };

    CHECK(!draws());
    CHECK(!clouds.awaited());

    // A world that arrives waits for its first.
    clouds.arrive();
    sky.clouds.cover = 0.5f;
    clouds.follow(sky, PICTURE, 0.0f, spent);
    CHECK(clouds.awaited());
    CHECK(draws());
    CHECK(!clouds.awaited());
    CHECK(!draws());

    sky.clouds.travel.x += 1.0;
    CHECK(!draws());
    sky.clouds.travel.x += 100.0;
    CHECK(draws());
    // A short way shows in the sky, and not in the light that comes from it.
    const uint64_t lit = clouds.lights();
    sky.clouds.travel.x += 40.0;
    CHECK(draws());
    CHECK(clouds.lights() == lit);
    // As the eye walks along with them, nothing changes.
    sky.clouds.travel.y += 100.0;
    sky.eye.y           += 100.0;
    CHECK(!draws());
    // Clouds that only drifted are none that change. Those of another cover change until they alone show, while they wait for a fade to end too.
    const auto follow = [&](float seconds) { clouds.follow(sky, PICTURE, seconds, spent); };
    sky.clouds.travel.x += 40.0;
    follow(0.0f);
    CHECK(runAll(clouds) > 0);
    follow(0.0f);
    CHECK(!clouds.areChanging());
    sky.clouds.cover = 0.6f;
    follow(0.0f);
    CHECK(runAll(clouds) > 0);
    follow(0.0f);
    CHECK(clouds.areChanging());
    follow(GLClouds::FADE_SECONDS);
    CHECK(clouds.areChanging());
    follow(GLClouds::FADE_SECONDS);
    CHECK(!clouds.areChanging());
    sky.toLight = glm::normalize(glm::vec3(0.1f, 1.0f, 0.0f));
    CHECK(draws());
    CHECK(clouds.lights() == 4u);

    // Under a closed cover the light stays the same wherever it has drifted.
    sky.clouds.cover = 1.0f;
    CHECK(draws());
    CHECK(clouds.lights() == 5u);
    sky.clouds.travel.x += 100.0;
    CHECK(draws());
    CHECK(clouds.lights() == 5u);
    // A rain darkens the clouds that stand there already.
    sky.clouds.dark = 0.3f;
    CHECK(!draws());
    CHECK(clouds.lights() == 6u);

    // While the clouds of a world that takes this one's place are drawn, as at Stop in the editor, these stay in the sky.
    clouds.arrive();
    clouds.follow(sky, PICTURE, 0.0f, spent);
    CHECK(clouds.awaited());
    CHECK(clouds.lights() == 6u);
    CHECK(draws());
    CHECK(!clouds.awaited());

    // A sharper picture gets a sharper dome at once, with the clouds in the sky all along.
    CHECK(spent.count() == 0u);
    clouds.follow(sky, 2 * PICTURE, 0.0f, spent);
    CHECK(spent.count() == 1u);
    CHECK(!clouds.awaited());
    CHECK(runAll(clouds) == 0);

    // The last of them fade out of the sky before their four textures go.
    sky.clouds.cover = 0.0f;
    clouds.follow(sky, 2 * PICTURE, 0.0f, spent);
    CHECK(clouds.lights() == 0u);
    CHECK(clouds.areChanging());
    CHECK(spent.count() == 1u);
    clouds.follow(sky, 2 * PICTURE, GLClouds::FADE_SECONDS, spent);
    CHECK(!clouds.areChanging());
    CHECK(spent.count() == 5u);
    CHECK(runAll(clouds) == 0);
}

TEST("a closed cover turns the sky gray and takes the sun's shadows away, and the clear sky after it is the one before it") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId eye = boxInTheSun(screen, 0.0f);
    const std::vector<Picture> frames = screen.shots({
        [&] { scene.environment().weather.clouds = 1.0f; },
        [&] { scene.environment().weather.clouds = 0.0f; },
    });
    REQUIRE(frames.size() == 3u);
    const Seen clear  = look(scene, eye, frames[0]);
    const Seen closed = look(scene, eye, frames[1]);
    CHECK(clear.blue > 0.4f);
    CHECK(closed.blue < 0.15f);
    CHECK(clear.shadow > 0.5f);
    CHECK(closed.shadow < 0.25f);
    CHECK(differing(frames[0], frames[2], 0) == 0.0f);
}

TEST("a closed cover lights the world alike wherever it has drifted to") {
    constexpr float ALIKE = 2.0f;  // Levels, about the least that an eye can tell.
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId eye = boxInTheSun(screen, 1.0f);
    WeatherSettings& weather = scene.environment().weather;
    std::vector<std::function<void()>> steps;
    for (int i = 0; i < 3; ++i) {
        steps.push_back([&] { weather.clouds = 0.0f; });
        steps.push_back([&] {
            weather.clouds = 1.0f;
            scene.state<WeatherForecast>().course->travel.x += 7000.0;
        });
    }
    const std::vector<Picture> frames = screen.shots(steps);
    REQUIRE(frames.size() == steps.size() + 1);
    float least = 255.0f, most = 0.0f;
    for (size_t i = 0; i < frames.size(); i += 2) {
        const float lit = luminance(frames[i].mean(Rect::around(pixelOf(scene, eye, shadedFloor(scene)), 2)));
        std::printf("  the floor is as bright as %.1f\n", lit);
        least = std::min(least, lit);
        most  = std::max(most, lit);
    }
    CHECK(most - least < ALIKE);
}

TEST("by day the clouds that the rain falls from show over it") {
    constexpr uint32_t PART = 40;  // The edge of a part of the sky, in pixels.
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId eye = boxInTheSun(screen, 1.0f);
    scene.environment().weather.rain = 1.0f;
    scene.get<Transform>(eye).rotation = glm::angleAxis(glm::radians(50.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    const Picture sky = screen.shot();
    float least = 255.0f, most = 0.0f;
    for (uint32_t y = 0; y + PART <= HEIGHT; y += PART) {
        for (uint32_t x = 0; x + PART <= WIDTH; x += PART) {
            const float part = luminance(sky.mean({x, y, x + PART, y + PART}));
            least = std::min(least, part);
            most  = std::max(most, part);
        }
    }
    std::printf("  its parts are as bright as %.0f to %.0f\n", least, most);
    CHECK(most > 1.15f * least);
}

TEST("in clouds that a strong wind drives, and while the last leave the sky and the first come back, no part of the sky nor the light that comes from it is brighter or darker in one frame than in the frames beside it") {
    constexpr int      DRIVEN = 90;    // Frames, in which a dome fades in over another.
    constexpr int      TURNS  = 240;   // The second in which the weather changes, and one each for the dome before it, the new sky and the light of that.
    constexpr float    FLICKS = 2.0f;  // Levels, about the least that an eye can tell.
    constexpr uint32_t PART   = 48;    // The edge of a part, in pixels.
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId eye = boxInTheSun(screen, 1.0f);
    const Rect shaded  = Rect::around(pixelOf(scene, eye, shadedFloor(scene)), 2);
    WeatherSettings& weather = scene.environment().weather;
    weather.windSpeed = 16.0f;

    std::vector<std::vector<float>> seen;  // Of each frame, how bright each part of its sky and the shaded floor are.
    screen.play(DRIVEN + 2 * TURNS, [&](int frame) {
        const Picture picture = screen.picture();
        std::vector<float>& parts = seen.emplace_back(1, luminance(picture.mean(shaded)));
        for (uint32_t y = 0; y < 2 * PART; y += PART) {
            for (uint32_t x = 0; x < WIDTH; x += PART) parts.push_back(luminance(picture.mean({x, y, x + PART, y + PART})));
        }
        if (frame != DRIVEN && frame != DRIVEN + TURNS) return;
        weather.clouds        = frame == DRIVEN ? 0.0f : 0.6f;
        weather.changeSeconds = 1.0f;
    });
    glm::vec2 most(0.0f);  // Of the light on the floor and of the sky.
    for (size_t i = 1; i + 1 < seen.size(); ++i) {
        for (size_t part = 0; part < seen[i].size(); ++part) {
            float& strays = part == 0 ? most.x : most.y;
            strays = std::max(strays, std::abs(seen[i][part] - 0.5f * (seen[i - 1][part] + seen[i + 1][part])));
        }
    }
    std::printf("  a frame strays from those beside it by %.2f levels in the sky's light and by %.2f in the sky at the most\n", most.x, most.y);
    CHECK(most.x < FLICKS);
    CHECK(most.y < FLICKS);
}

TEST("no star shines through a closed cover, however far away the clouds are, nor under them where the ground ends") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId eye = boxInTheSun(screen, 1.0f);
    scene.environment().sky.sunElevation = -30.0f;
    const std::vector<Picture> frames = screen.shots({[&] { scene.environment().weather.clouds = 0.0f; }});
    REQUIRE(frames.size() == 2u);
    // The sky goes on below the horizon, down to the far edge of the floor.
    const auto ground = static_cast<uint32_t>(pixelOf(scene, eye, {0.0f, 0.0f, -20.0f}).y) - 2;
    const int closed  = starsLow(frames[0], ground);
    const int clear   = starsLow(frames[1], ground);
    std::printf("  %d pixels of stars under the clouds, %d in the clear night\n", closed, clear);
    CHECK(clear > 20);
    CHECK(closed == 0);
}

TEST("the loading screen of a world under clouds lifts once they stand in the sky") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    const GLClouds& clouds = screen.gl().sky().clouds();
    int coveredFor = 0, drawnAfter = 0;
    arrival.play([&] { boxInTheSun(screen, 0.0f); }, [&] { boxInTheSun(screen, 0.6f); }, [&](int after) {
        if (drawnAfter == 0 && clouds.lights() > 0) drawnAfter = after;
        if (coveredFor == 0 && !arrival.covered()) coveredFor = after;
        return coveredFor > 0 && drawnAfter > 0;
    });
    std::printf("  the clouds drawn after %d frames, the screen lifted after %d\n", drawnAfter, coveredFor);
    REQUIRE(drawnAfter > 0);
    CHECK(coveredFor >= drawnAfter);
}

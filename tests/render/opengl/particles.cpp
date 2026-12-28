// Where a particle's card lies in the world, and how much of the light it takes.

#include <cmath>
#include <cstdio>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtx/quaternion.hpp>

#include "core/frame/live_particles.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"

#include "harness/check.h"
#include "harness/watch.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr float HALF_WIDTH      = 0.03f;  // of a streak, in meters
constexpr float PUFF_HALF_WIDTH = 0.2f;

// One hard red particle that leaves at @p speed and stays as it is.
ParticleEmitter oneRed(float halfWidth, float speed) {
    ParticleEmitter one;
    one.rate         = 0.0f;
    one.burst        = 1;
    one.angle        = 0.0f;
    one.speed        = {speed, speed};
    one.lifetime     = {1000.0f, 1000.0f};
    one.acceleration = glm::vec3(0.0f);
    one.size         = {halfWidth, halfWidth};
    one.softness     = 0.0f;
    one.color.keys   = {{0.0f, {1.0f, 0.0f, 0.0f, 1.0f}}};
    one.sizeOverLife.keys.clear();
    return one;
}

// One that leaves @p from at @p velocity and is stretched along a second of its travel.
EntityId streak(Scene& scene, const glm::vec3& from, const glm::vec3& velocity) {
    const float speed = glm::length(velocity);
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = from;
    pose.rotation = glm::rotation(glm::vec3(0.0f, 1.0f, 0.0f), velocity / speed);  // it leaves along the emitter's +Y
    scene.add(id, pose);
    ParticleEmitter spark = oneRed(HALF_WIDTH, speed);
    spark.render  = ParticleRender::Stretched;
    spark.stretch = 1.0f;
    scene.add(id, spark);
    return id;
}

// Smoke at eye height that gives off @p emission of its color: a puff that hangs there, or a trail that climbs through it.
void smoke(Scene& scene, float x, bool trail, float emission, float softness = 0.0f) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = {x, trail ? 0.6f : 1.6f, 0.0f};
    scene.add(id, pose);
    ParticleEmitter puff = oneRed(PUFF_HALF_WIDTH, trail ? 1.0f : 0.0f);
    puff.blend       = ParticleBlend::Alpha;
    puff.render      = trail ? ParticleRender::Trail : ParticleRender::Billboard;
    puff.trailLength = 3.0f;
    puff.intensity   = 0.3f;  // below white, where more light would no longer show
    puff.emission    = emission;
    puff.softness    = softness;
    scene.add(id, puff);
}

} // namespace

TEST("a stretched particle is drawn from where it is back along its flight, across the view, away from the eye and toward it") {
    Screen screen;
    Scene& scene = screen.scene();
    scene.environment().sky.sunElevation = -30.0f;  // a dark sky, against which they show
    const glm::vec3 from(0.0f, 1.6f, 5.0f);
    const EntityId eye = addEye(scene, from, {0.0f, 1.6f, 0.0f});
    struct Flight {
        const char* name;
        glm::vec3   from;  // the eye's right, up and back
        glm::vec3   velocity;
    };
    const Flight flights[] = {
        {"across the view", {-0.5f, 0.8f, -3.0f}, {1.5f, 0.0f, 0.0f}},
        {"straight away from the eye", {0.4f, -0.3f, -3.0f}, {0.0f, 0.0f, -2.0f}},
        {"toward it, past its left", {-0.6f, -0.3f, -1.5f}, {-0.2f, -0.1f, 2.0f}},
    };
    std::vector<EntityId> sparks;
    for (const Flight& flight : flights) sparks.push_back(streak(scene, from + flight.from, flight.velocity));

    Watch& seen = watch(screen.game());
    Picture frame;
    std::vector<glm::vec3> heads;
    screen.play(2, [&](int number) {
        if (number != 2) return;
        frame = screen.picture();
        for (const EntityId spark : sparks) {
            const LiveParticles::Pool* pool = seen.frame().particles->poolOf(spark);
            REQUIRE(pool);
            REQUIRE(pool->particles.size() == 1u);
            heads.push_back(pool->particles.front().position);
        }
    });

    REQUIRE(heads.size() == sparks.size());
    const auto redAt = [&](const glm::vec2& pixel) { return static_cast<double>(frame.mean(Rect::around(pixel, 1)).x); };
    for (size_t i = 0; i < heads.size(); ++i) {
        const glm::vec2 head = pixelOf(scene, eye, heads[i]);
        const glm::vec2 tail = pixelOf(scene, eye, heads[i] - flights[i].velocity);  // a second behind
        const glm::vec2 past = glm::normalize(head - tail) * 12.0f;
        std::printf("  %s, %.0f pixels long:", flights[i].name, static_cast<double>(glm::length(head - tail)));
        for (const float share : {0.05f, 0.35f, 0.65f, 0.95f}) {
            const double red = redAt(glm::mix(head, tail, share));
            std::printf(" %.0f", red);
            CHECK(red > 100.0);
        }
        std::printf(", past its ends %.0f and %.0f\n", redAt(head + past), redAt(tail - past));
        CHECK(redAt(head + past) < 50.0);
        CHECK(redAt(tail - past) < 50.0);
    }
}

TEST("smoke gives off its emission's share of its color, and the light takes only the rest, on a card as on a trail") {
    Screen screen;
    Scene& scene = screen.scene();
    scene.environment().sky.sunElevation = -30.0f;  // dark, but for one lamp
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 1.6f, 0.0f});
    addLamp(scene, {-1.5f, 1.6f, 1.0f}, glm::vec3(1.0f), 6.0f, 2.0f);
    struct Smoke {
        const char* name;
        float       x;  // under the lamp to the left, and in the dark as far to the right
        bool        trail;
        float       emission;
    };
    const Smoke smokes[] = {
        {"a card that gives off all", 0.75f, false, 1.0f},
        {"a card that gives off none", 1.25f, false, 0.0f},
        {"a trail that gives off all", 1.75f, true, 1.0f},
        {"a trail that gives off none", 2.25f, true, 0.0f},
    };
    for (const Smoke& each : smokes) {
        for (const float side : {-1.0f, 1.0f}) smoke(scene, side * each.x, each.trail, each.emission);
    }

    Picture frame;
    screen.play(90, [&](int number) { if (number == 90) frame = screen.picture(); });

    const auto redAt = [&](float x) { return static_cast<double>(frame.mean(Rect::around(pixelOf(scene, eye, {x, 1.6f, 0.0f}), 2)).x); };
    for (const Smoke& each : smokes) {
        const double lamplit = redAt(-each.x);
        const double dark    = redAt(each.x);
        std::printf("  %s: %.0f under the lamp, %.0f in the dark\n", each.name, lamplit, dark);
        if (each.emission == 1.0f) {
            CHECK(dark > 100.0);
            CHECK(std::abs(lamplit - dark) < 2.0);
        } else {
            CHECK(lamplit > 100.0);
            CHECK(dark < 30.0);
        }
    }
}

TEST("a particle fades where it comes near a surface, over its softness's share of its size, on a card as on a trail") {
    Screen screen;
    Scene& scene = screen.scene();
    scene.environment().sky.sunElevation = -30.0f;  // dark, so that only what they give off shows
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 1.6f, 0.0f});
    const Shapes shapes(screen.resources());
    // A wall that begins a quarter of their size behind those on the left.
    const float gap = 0.25f * PUFF_HALF_WIDTH;
    place(scene, shapes.cube, material(screen.resources(), "test:wall", glm::vec3(0.1f)), {-2.0f, 1.6f, -gap - 0.5f}, {4.0f, 4.0f, 1.0f});
    struct Puff {
        const char* name;
        float       x;  // before the wall to the left, and with nothing behind it as far to the right
        bool        trail;
        float       softness;
    };
    const Puff puffs[] = {
        {"a soft card", 0.75f, false, 1.0f},
        {"a card soft over a tenth of its size", 1.25f, false, 0.1f},
        {"a soft trail", 1.75f, true, 1.0f},
        {"a trail soft over a tenth of its size", 2.25f, true, 0.1f},
    };
    for (const Puff& each : puffs) {
        for (const float side : {-1.0f, 1.0f}) smoke(scene, side * each.x, each.trail, 1.0f, each.softness);
    }

    Picture frame;
    screen.play(90, [&](int number) { if (number == 90) frame = screen.picture(); });

    const auto redAt = [&](float x) { return static_cast<double>(frame.mean(Rect::around(pixelOf(scene, eye, {x, 1.6f, 0.0f}), 2)).x); };
    for (const Puff& each : puffs) {
        const double before = redAt(-each.x);
        const double open   = redAt(each.x);
        std::printf("  %s: %.0f before the wall, %.0f in the open\n", each.name, before, open);
        CHECK(open > 100.0);
        if (each.softness == 1.0f) {
            CHECK(before < 0.8 * open);
        } else {
            CHECK(std::abs(before - open) < 2.0);
        }
    }
}

// Where a particle's card lies in the world, and the order that cards at one depth blend in.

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

constexpr float HALF_WIDTH = 0.03f;  // of a streak, in meters

// One hard red particle that leaves @p from at @p velocity and is stretched along a second of its travel.
EntityId streak(Scene& scene, const glm::vec3& from, const glm::vec3& velocity) {
    const float speed = glm::length(velocity);
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = from;
    pose.rotation = glm::rotation(glm::vec3(0.0f, 1.0f, 0.0f), velocity / speed);  // it leaves along the emitter's +Y
    scene.add(id, pose);
    ParticleEmitter spark;
    spark.render       = ParticleRender::Stretched;
    spark.stretch      = 1.0f;
    spark.rate         = 0.0f;
    spark.burst        = 1;
    spark.angle        = 0.0f;
    spark.speed        = {speed, speed};
    spark.lifetime     = {1000.0f, 1000.0f};
    spark.acceleration = glm::vec3(0.0f);
    spark.size         = {HALF_WIDTH, HALF_WIDTH};
    spark.softness     = 0.0f;
    spark.color.keys   = {{0.0f, {1.0f, 0.0f, 0.0f, 1.0f}}};
    spark.sizeOverLife.keys.clear();
    scene.add(id, spark);
    return id;
}

// One card of smoke that stays at @p at, half clear, in a light of its own, so no other changes it.
void puff(Scene& scene, const glm::vec3& at, const glm::vec3& color) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    scene.add(id, pose);
    ParticleEmitter smoke;
    smoke.blend        = ParticleBlend::Alpha;
    smoke.emission     = 1.0f;
    smoke.shape        = EmitShape::Point;
    smoke.rate         = 0.0f;
    smoke.burst        = 1;
    smoke.speed        = {0.0f, 0.0f};
    smoke.lifetime     = {1000.0f, 1000.0f};
    smoke.acceleration = glm::vec3(0.0f);
    smoke.size         = {0.2f, 0.2f};
    smoke.softness     = 0.0f;
    smoke.color.keys   = {{0.0f, glm::vec4(color, 0.5f)}};
    smoke.sizeOverLife.keys.clear();
    scene.add(id, smoke);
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

TEST("two puffs of smoke at one depth keep their order, however many others are drawn with them") {
    Screen screen;
    Scene& scene = screen.scene();
    scene.environment().sky.sunElevation = -30.0f;  // a dark sky, against which they show
    const glm::vec3 middle(0.0f, 1.6f, 0.0f);
    const glm::vec3 red(0.3f, 0.0f, 0.0f);
    puff(scene, middle, red);
    puff(scene, middle, {0.0f, 0.3f, 0.0f});
    addEye(scene, middle + glm::vec3(0.0f, 0.0f, 3.0f), middle);

    const std::vector<Picture> frames = screen.shots({[&] {
        // Low in front of the two. Past sixteen elements std::sort no longer leaves equal ones as they came.
        for (int i = 0; i < 20; ++i) puff(scene, {-1.0f + 0.1f * static_cast<float>(i), 1.0f, 1.0f}, red);
    }});
    REQUIRE(frames.size() == 2u);
    const Rect seen = Rect::around({WIDTH / 2.0f, HEIGHT / 2.0f}, 3);
    const glm::vec3 alone   = frames[0].mean(seen);
    const glm::vec3 crowded = frames[1].mean(seen);
    std::printf("  alone: red %.0f, green %.0f; among others: red %.0f, green %.0f\n", alone.x, alone.y, crowded.x, crowded.y);
    REQUIRE(alone.y > 1.2f * alone.x);
    CHECK_NEAR(crowded, alone, static_cast<float>(SAME_LEVELS));
}

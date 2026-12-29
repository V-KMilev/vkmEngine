// What a frame draws of the live particles.

#include "core/frame/live_particles.h"
#include "core/host_chrome.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "system/render/decal_table.h"
#include "system/render/render_view.h"
#include "system/visibility/visibility_system.h"

#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Seen {
    World            frame;
    VisibilitySystem cull;
    LiveParticles    live;
    RenderView       view;
    DecalTable       decals;

    Seen() {
        frame.chrome.viewport = {0, 0, 320, 180};
        const EntityId eye = frame.scene.createEntity();
        Transform pose;
        pose.position = {0.0f, 0.0f, 10.0f};
        frame.scene.add(eye, pose);
        frame.scene.add(eye, Camera{});
    }

    EntityId emitter(ParticleBlend blend, SeenBy seenBy = SeenBy::All) {
        const EntityId id = frame.scene.createEntity();
        frame.scene.add(id, Transform{});
        ParticleEmitter emitter;
        emitter.blend  = blend;
        emitter.seenBy = seenBy;
        frame.scene.add(id, emitter);
        return id;
    }

    void particle(EntityId emitter, float age, float lifetime, const glm::vec3& at = glm::vec3(0.0f)) {
        LiveParticles::Pool& pool = live.pools[emitter.slot()];
        pool.emitter = emitter;
        Particle p;
        p.position = at;
        p.age      = age;
        p.lifetime = lifetime;
        p.size     = 2.0f;
        pool.particles.push_back(p);
    }

    void build() {
        beginWork(frame);
        cull.update(frame);
        frame.particles = &live;
        view.build(frame.scene, frame, decals);
    }
};

} // namespace

TEST("each particle that the eye sees is drawn as its age, its sheet and its blend say") {
    Seen seen;
    Scene& scene = seen.frame.scene;
    const EntityId spark = seen.emitter(ParticleBlend::Additive);
    const EntityId smoke = seen.emitter(ParticleBlend::Alpha);
    const EntityId haze  = seen.emitter(ParticleBlend::Distortion);
    const EntityId body  = seen.emitter(ParticleBlend::Additive, SeenBy::AllButEye);
    const EntityId away  = seen.emitter(ParticleBlend::Additive);
    ParticleEmitter& sparks = scene.get<ParticleEmitter>(spark);
    sparks.intensity      = 3.0f;
    sparks.lightIntensity = 10.0f;
    ParticleEmitter& smokes = scene.get<ParticleEmitter>(smoke);
    smokes.sheetColumns = 128;
    smokes.sheetRows    = 1;
    smokes.emission     = 3.0f;
    // A quarter through its life, at its end because it has no life, and just born.
    seen.particle(spark, 1.0f, 4.0f);
    seen.particle(spark, 0.5f, 0.0f);
    seen.particle(spark, 0.0f, 2.0f);
    // Just born, so its frame of the sheet is the one that it began with.
    seen.particle(smoke, 0.0f, 1.0f);
    for (const EntityId id : {haze, body}) seen.particle(id, 0.1f, 1.0f);
    seen.live.pools[smoke.slot()].particles.back().frame = 100;
    seen.particle(away, 0.1f, 1.0f, {0.0f, 0.0f, 30.0f});

    seen.build();

    const RenderView::SceneLists& lists = seen.view.lists;
    const auto& drawn = lists.particlesOf(ParticleBlend::Additive).billboards;
    REQUIRE(drawn.size() == 3);
    const float lives[] = {0.25f, 1.0f, 0.0f};
    for (size_t i = 0; i < 3; ++i) {
        const glm::vec4 color = sparks.color.at(lives[i]);
        CHECK_NEAR(drawn[i].positionSize.w, 2.0f * sparks.sizeOverLife.at(lives[i]), 1e-6f);
        CHECK_NEAR(drawn[i].color, glm::vec4(glm::vec3(color) * 3.0f, color.w), 1e-6f);
    }
    // Each particle counts by its alpha, so the one at its end gives no light.
    const float shine = sparks.color.at(0.25f).w + sparks.color.at(1.0f).w + sparks.color.at(0.0f).w;
    REQUIRE(lists.lights.size() == 1);
    CHECK_NEAR(lists.lights[0].intensity, 10.0f * shine, 1e-4f);
    CHECK(!lists.lights[0].inCaptures);

    const auto& sheet = lists.particlesOf(ParticleBlend::Alpha).billboards;
    REQUIRE(sheet.size() == 1);
    CHECK_NEAR(glm::vec2(sheet[0].uvRect), glm::vec2(100.0f / 128.0f, 0.0f), 1e-6f);
    CHECK_NEAR(glm::vec2(sheet[0].uvRect.z, sheet[0].uvRect.w), glm::vec2(1.0f / 128.0f, 1.0f), 1e-6f);
    // More than its whole color would leave the scene's light less than none of it.
    CHECK(sheet[0].trail.w == 1.0f);
    CHECK(lists.particlesOf(ParticleBlend::Distortion).billboards.size() == 1);
}

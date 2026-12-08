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

TEST("a particle is drawn at its share of its life on its size curve and color gradient, one with no life at its end") {
    Seen seen;
    const EntityId id = seen.emitter(ParticleBlend::Additive);
    ParticleEmitter& emitter = seen.frame.scene.get<ParticleEmitter>(id);
    emitter.intensity      = 3.0f;
    emitter.lightIntensity = 10.0f;
    // A quarter through its life, at its end because it has no life, and just born.
    seen.particle(id, 1.0f, 4.0f);
    seen.particle(id, 0.5f, 0.0f);
    seen.particle(id, 0.0f, 2.0f);

    seen.build();

    const auto& drawn = seen.view.lists.particlesOf(ParticleBlend::Additive).billboards;
    REQUIRE(drawn.size() == 3);
    const float lives[] = {0.25f, 1.0f, 0.0f};
    for (size_t i = 0; i < 3; ++i) {
        const glm::vec4 color = emitter.color.at(lives[i]);
        CHECK_NEAR(drawn[i].positionSize.w, 2.0f * emitter.sizeOverLife.at(lives[i]), 1e-6f);
        CHECK_NEAR(drawn[i].color, glm::vec4(glm::vec3(color) * 3.0f, color.w), 1e-6f);
    }
    // Each particle counts by its alpha, so the one at its end gives no light.
    const float shine = emitter.color.at(0.25f).w + emitter.color.at(1.0f).w + emitter.color.at(0.0f).w;
    REQUIRE(seen.view.lists.lights.size() == 1);
    CHECK_NEAR(seen.view.lists.lights[0].intensity, 10.0f * shine, 1e-4f);
    CHECK(!seen.view.lists.lights[0].inCaptures);
}

TEST("a sheet of many columns is read as it says, each frame its own share of the texture") {
    Seen seen;
    const EntityId id = seen.emitter(ParticleBlend::Alpha);
    ParticleEmitter& emitter = seen.frame.scene.get<ParticleEmitter>(id);
    emitter.sheetColumns = 128;
    emitter.sheetRows    = 1;
    seen.particle(id, 0.0f, 1.0f);
    seen.live.pools[id.slot()].particles.back().frame = 100;

    seen.build();

    const auto& drawn = seen.view.lists.particlesOf(ParticleBlend::Alpha).billboards;
    REQUIRE(drawn.size() == 1);
    CHECK_NEAR(glm::vec2(drawn[0].uvRect), glm::vec2(100.0f / 128.0f, 0.0f), 1e-6f);
    CHECK_NEAR(glm::vec2(drawn[0].uvRect.z, drawn[0].uvRect.w), glm::vec2(1.0f / 128.0f, 1.0f), 1e-6f);
}

TEST("particles are listed by their blend, and none of the eye's own are drawn for a body it does not see") {
    Seen seen;
    const EntityId fire  = seen.emitter(ParticleBlend::Additive);
    const EntityId smoke = seen.emitter(ParticleBlend::Alpha);
    const EntityId haze  = seen.emitter(ParticleBlend::Distortion);
    const EntityId body  = seen.emitter(ParticleBlend::Additive, SeenBy::AllButEye);
    const EntityId away  = seen.emitter(ParticleBlend::Additive);
    for (const EntityId id : {fire, smoke, haze, body}) seen.particle(id, 0.1f, 1.0f);
    seen.particle(fire, 0.2f, 1.0f, {0.5f, 0.0f, 0.0f});
    seen.particle(away, 0.1f, 1.0f, {0.0f, 0.0f, 30.0f});

    seen.build();

    CHECK(seen.view.lists.particlesOf(ParticleBlend::Additive).billboards.size() == 2);
    CHECK(seen.view.lists.particlesOf(ParticleBlend::Alpha).billboards.size() == 1);
    CHECK(seen.view.lists.particlesOf(ParticleBlend::Distortion).billboards.size() == 1);
}

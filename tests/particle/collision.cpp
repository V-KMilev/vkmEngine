// What particles strike holds them.

#include <algorithm>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "core/frame/live_particles.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/watch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a colliding particle at rest on a floor stays on it at any frame rate, however little it falls a frame") {
    // At 4000 ticks a second, a resting particle falls 0.6 micrometers in each tick.
    for (const uint32_t rate : {60u, 1000u, 4000u}) {
        Game game(rate);
        Scene& scene = game.scene();
        addFloor(scene, 0.0f);

        const EntityId id = scene.createEntity();
        Transform pose;
        pose.position = {0.0f, 0.05f, 0.0f};
        scene.add(id, pose);
        ParticleEmitter emitter;
        emitter.rate         = 0.0f;
        emitter.burst        = 1;
        emitter.speed        = {0.0f, 0.0f};
        emitter.lifetime     = {30.0f, 30.0f};
        emitter.acceleration = {0.0f, -9.81f, 0.0f};
        emitter.collide      = true;
        emitter.bounce       = 0.0f;
        scene.add(id, emitter);

        Watch& seen  = watch(game);
        float lowest = pose.position.y;
        game.run(static_cast<int>(2 * rate), [&](int) {
            const LiveParticles* live = seen.frame().particles;
            const LiveParticles::Pool* pool = live ? live->poolOf(id) : nullptr;
            if (pool) {
                for (const Particle& p : pool->particles) lowest = std::min(lowest, p.position.y);
            }
        });
        CHECK(lowest >= 0.0f);
    }
}

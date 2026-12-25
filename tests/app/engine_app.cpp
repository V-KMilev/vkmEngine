// Which of the engine's systems a host gets for what it shows.

#include <algorithm>
#include <cstddef>

#include "core/frame/live_particles.h"
#include "core/frame_context.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"
#include "ecs/scene.h"
#include "engine_app.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"
#include "harness/watch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a server stands a crate on its terrain with nothing made or culled for a picture, and asks for no camera") {
    Game server(60, Vkm::App::Shows::Nothing);
    Scene& scene = server.scene();
    addTerrain(scene, server.resources(), 2.0f);
    const EntityId crate = addCrate(scene, {3.0f, 2.52f, 3.0f});
    const size_t meshes  = server.resources().countOfType<MeshAsset>();
    const Watch& seen    = watch(server);

    server.run(120, [&](int) {
        CHECK(!seen.frame().terrain);
        CHECK(!seen.frame().visibility);
    });
    CHECK_NEAR(positionOf(scene, crate).y, 2.5f, 0.01f);
    CHECK(server.resources().countOfType<MeshAsset>() == meshes);
    CHECK(countInLog("No active camera found for visibility") == 0);
}

namespace {

struct Effects {
    size_t most   = 0;      ///< The most particles that one emitter had at once.
    int    puff   = -1;     ///< The frame in which the emitter that fires once was gone.
    int    hidden = -1;     ///< The same for one that is hidden right after it fired.
    int    trail  = -1;     ///< The same for one that gives off particles until it is told to end.
    bool   waits  = false;  ///< Whether one that has given off nothing is still there.
};

Effects playEffects(Game& game) {
    Scene& scene = game.scene();
    const auto add = [&](const ParticleEmitter& emitter) {
        const EntityId id = scene.createEntity();
        scene.add(id, Transform{});
        scene.add(id, emitter);
        return id;
    };
    ParticleEmitter emitter;
    // No whole number of frames, or rounding would choose the last one.
    emitter.lifetime = {0.09f, 0.09f};
    const EntityId trail = add(emitter);

    emitter.emitting         = false;
    emitter.destroyWhenSpent = true;
    const EntityId waiting = add(emitter);

    emitter.burst = 8;
    const EntityId puff   = add(emitter);
    const EntityId hidden = add(emitter);

    const Watch& seen = watch(game);
    Effects out;
    game.run(40, [&](int frame) {
        for (const auto& [slot, pool] : seen.frame().particles->pools) {
            out.most = std::max(out.most, pool.particles.size());
        }
        if (out.puff < 0 && !scene.isAlive(puff)) out.puff = frame;
        if (out.hidden < 0 && !scene.isAlive(hidden)) out.hidden = frame;
        if (out.trail < 0 && !scene.isAlive(trail)) out.trail = frame;
        if (frame == 1) setHidden(scene, hidden, true);
        if (frame != 20) return;
        ParticleEmitter& ending = scene.get<ParticleEmitter>(trail);
        ending.emitting         = false;
        ending.destroyWhenSpent = true;
    });
    out.waits = scene.isAlive(waiting);
    return out;
}

} // namespace

TEST("a server makes no particle, and removes an emitter's entity in the frame in which a game that shows them does") {
    Game shown;
    Game server(60, Vkm::App::Shows::Nothing);
    const Effects seen   = playEffects(shown);
    const Effects unseen = playEffects(server);

    CHECK(seen.most == 8u);
    CHECK(seen.puff > 2);
    CHECK(seen.hidden == 2);
    CHECK(seen.trail > 21);
    CHECK(unseen.most == 0u);
    CHECK(unseen.puff == seen.puff);
    CHECK(unseen.hidden == seen.hidden);
    CHECK(unseen.trail == seen.trail);
    CHECK(seen.waits);
    CHECK(unseen.waits);
}

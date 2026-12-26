// Particle emitters as a game runs them.

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

#include "core/clock.h"
#include "core/frame/live_particles.h"
#include "core/host_chrome.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "system/physics/teleport.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"
#include "harness/watch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

EntityId addEmitter(
    Scene& scene,
    const glm::vec3& at = glm::vec3(0.0f),
    const glm::quat& turn = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)
) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    pose.rotation = turn;
    scene.add(id, pose);
    ParticleEmitter emitter;
    emitter.rate         = 0.0f;
    emitter.lifetime     = {10.0f, 10.0f};
    emitter.speed        = {1.0f, 1.0f};
    emitter.acceleration = glm::vec3(0.0f);
    scene.add(id, emitter);
    return id;
}

const std::vector<Particle>& particlesOf(const Watch& seen, EntityId emitter) {
    static const std::vector<Particle> none;
    const LiveParticles::Pool* pool = seen.frame().particles ? seen.frame().particles->poolOf(
        emitter
    ) : nullptr;
    return pool ? pool->particles : none;
}

glm::vec3 birthOf(const Particle& p) { return p.position - p.velocity * p.age; }

} // namespace

TEST("an emitter bears its rate a second, its rate a meter and its burst, up to the most particles that it may hold") {
    Game game;
    Scene& scene = game.scene();
    const EntityId timed = addEmitter(scene);
    scene.get<ParticleEmitter>(timed).rate = 30.0f;
    const EntityId trailing = addEmitter(scene, {0.0f, 0.0f, 5.0f});
    scene.get<ParticleEmitter>(trailing).ratePerMeter = 4.0f;
    const EntityId burst = addEmitter(scene, {0.0f, 0.0f, 10.0f});
    scene.get<ParticleEmitter>(burst).emitting = false;
    scene.get<ParticleEmitter>(burst).burst    = 50;
    const EntityId flood = addEmitter(scene, {0.0f, 0.0f, 15.0f});
    scene.add(flood, makeName("Flood"));
    scene.get<ParticleEmitter>(flood).burst = ParticleEmitter::MAX_PARTICLES;

    Watch& seen = watch(game);
    size_t burstAfterOne = 0;
    size_t most          = 0;
    game.run(60, [&](int frame) {
        scene.get<Transform>(trailing).position.x += 0.1f;
        if (frame == 1) burstAfterOne = particlesOf(seen, burst).size();
        most = std::max(most, particlesOf(seen, flood).size());
        if (frame != 3) return;
        // Full to the last one, but none was turned away yet.
        CHECK(most == ParticleEmitter::MAX_PARTICLES);
        CHECK(countInLog("Emitter 'Flood'") == 0);
        scene.get<ParticleEmitter>(flood).rate = 1000.0f;
    });

    CHECK(particlesOf(seen, timed).size() == 30);
    CHECK(particlesOf(seen, trailing).size() >= 23);
    CHECK(particlesOf(seen, trailing).size() <= 24);
    CHECK(burstAfterOne == 50);
    CHECK(particlesOf(seen, burst).size() == 50);
    CHECK(most == ParticleEmitter::MAX_PARTICLES);
    CHECK(countInLog("Emitter 'Flood'") == 1);
}

TEST("an emitter fires its burst as it appears, unless burstOnStart is off, and each time bursting is set, and its number stays") {
    Game game;
    Scene& scene = game.scene();
    const EntityId starting = addEmitter(scene);
    const EntityId waiting  = addEmitter(scene, {0.0f, 0.0f, 5.0f});
    for (const EntityId id : {starting, waiting}) {
        ParticleEmitter& emitter = scene.get<ParticleEmitter>(id);
        emitter.emitting     = false;
        emitter.burst        = 20;
        emitter.burstOnStart = id == starting;
    }

    Watch& seen = watch(game);
    std::vector<size_t> ofStarting, ofWaiting;
    game.run(5, [&](int frame) {
        ofStarting.push_back(particlesOf(seen, starting).size());
        ofWaiting.push_back(particlesOf(seen, waiting).size());
        if (frame != 2 && frame != 3) return;
        for (const EntityId id : {starting, waiting}) scene.get<ParticleEmitter>(id).bursting = true;
    });

    CHECK(ofStarting == std::vector<size_t>{20, 20, 40, 60, 60});
    CHECK(ofWaiting == std::vector<size_t>{0, 0, 20, 40, 40});
    CHECK(scene.get<ParticleEmitter>(starting).burst == 20);
    CHECK(scene.get<ParticleEmitter>(waiting).burst == 20);
}

TEST("an emitter on a body that is teleported bears nothing along the way, and nothing at the jump's speed") {
    Game game;
    Scene& scene = game.scene();
    const EntityId cart = addCrate(scene, glm::vec3(0.0f));
    bodyOf(scene, cart).gravityScale = 0.0f;
    const EntityId trailing = addEmitter(scene);
    HierarchyOperations::setParent(scene, trailing, cart);
    ParticleEmitter& emitter = scene.get<ParticleEmitter>(trailing);
    emitter.shape           = EmitShape::Point;
    emitter.rate            = 60.0f;
    emitter.ratePerMeter    = 5.0f;
    emitter.inheritVelocity = 1.0f;
    Transform to;
    to.position = {60.0f, 0.0f, 0.0f};

    Watch& seen = watch(game);
    game.run(20, [&](int frame) {
        if (frame == 10) teleport(scene, cart, to);
    });

    // One a frame: ten where the cart stood, then ten where it was put.
    const std::vector<Particle>& born = particlesOf(seen, trailing);
    REQUIRE(born.size() == 20);
    for (size_t i = 0; i < born.size(); ++i) {
        CHECK_NEAR(birthOf(born[i]), i < 10 ? glm::vec3(0.0f) : to.position, 1e-3f);
        CHECK_NEAR(glm::length(born[i].velocity), 1.0f, 1e-3f);
    }
}

TEST("living particles and their trails go along with a moving emitter by its share of following, and with a teleport not at all") {
    for (const float follow : {0.0f, 0.5f, 1.0f}) {
        Game game;
        Scene& scene = game.scene();
        const EntityId torch = addCrate(scene, glm::vec3(0.0f));
        bodyOf(scene, torch).gravityScale = 0.0f;
        const EntityId flame = addEmitter(scene);
        HierarchyOperations::setParent(scene, flame, torch);
        ParticleEmitter& emitter = scene.get<ParticleEmitter>(flame);
        emitter.shape    = EmitShape::Point;
        emitter.emitting = false;
        emitter.burst    = 1;
        emitter.speed    = {0.0f, 0.0f};
        emitter.render   = ParticleRender::Trail;
        emitter.follow   = follow;
        Transform far;
        far.position = {60.0f, 0.0f, 0.0f};

        Watch& seen = watch(game);
        const auto at = [&](EntityId id) { return scene.get<Transform>(id).position.x; };
        const auto particle = [&] { return particlesOf(seen, flame).at(0).position.x; };
        float before = 0.0f;
        float left   = 0.0f;
        game.run(30, [&](int frame) {
            if (frame == 4) {
                before = particle() - at(torch) * follow;
                bodyOf(scene, torch).linearVelocity = {3.0f, 0.0f, 0.0f};
            }
            if (frame == 24) {
                REQUIRE(at(torch) > 0.5f);
                CHECK_NEAR(particle() - at(torch) * follow, before, 0.06f);
                bodyOf(scene, torch).linearVelocity = glm::vec3(0.0f);
            }
            if (frame == 26) {
                left = particle();
                teleport(scene, torch, far);
            }
        });
        CHECK(at(torch) > 50.0f);
        CHECK_NEAR(particle(), left, 0.06f);
    }
}

TEST("a hidden emitter keeps no particles, and a burst that came due meanwhile fires once it is shown, that one time") {
    Game game;
    Scene& scene = game.scene();
    const EntityId flame = addEmitter(scene);
    scene.get<ParticleEmitter>(flame).rate = 30.0f;
    const EntityId sparks = addEmitter(scene, {0.0f, 0.0f, 5.0f});
    scene.get<ParticleEmitter>(sparks).emitting = false;
    scene.get<ParticleEmitter>(sparks).burst    = 20;
    const EntityId puff = addEmitter(scene, {0.0f, 0.0f, 10.0f});
    scene.get<ParticleEmitter>(puff).emitting     = false;
    scene.get<ParticleEmitter>(puff).burst        = 8;
    scene.get<ParticleEmitter>(puff).burstOnStart = false;
    const EntityId lamp = scene.createEntity();
    scene.add(lamp, Transform{});
    for (const EntityId part : {flame, sparks, puff}) HierarchyOperations::setParent(scene, part, lamp);
    scene.add(lamp, Hidden{});

    Watch& seen = watch(game);
    const auto counts = [&] {
        return std::vector<size_t>{
            particlesOf(seen, flame).size(),
            particlesOf(seen, sparks).size(),
            particlesOf(seen, puff).size()
        };
    };
    std::vector<size_t> hidden, shown, later, hiddenAgain, shownAgain;
    game.run(22, [&](int frame) {
        if (frame == 5) scene.get<ParticleEmitter>(puff).bursting = true;
        if (frame == 10) {
            hidden = counts();
            scene.remove<Hidden>(lamp);
        }
        if (frame == 11) shown = counts();
        if (frame == 20) {
            later = counts();
            scene.add(lamp, Hidden{});
        }
        if (frame == 21) {
            hiddenAgain = counts();
            scene.remove<Hidden>(lamp);
        }
        if (frame == 22) shownAgain = counts();
    });

    CHECK(hidden == std::vector<size_t>{0, 0, 0});
    CHECK(shown == std::vector<size_t>{0, 20, 8});
    CHECK(later == std::vector<size_t>{5, 20, 8});
    CHECK(hiddenAgain == std::vector<size_t>{0, 0, 0});
    CHECK(shownAgain == std::vector<size_t>{0, 0, 0});
}

TEST("a preview plays every effect while the world stands still, but the bursts of the chosen ones alone, over and over, and leaves the emitters as they were") {
    Game game;
    Scene& scene = game.scene();
    const EntityId puff   = addEmitter(scene);
    const EntityId other  = addEmitter(scene, {5.0f, 0.0f, 0.0f});
    const EntityId steady = addEmitter(scene, {10.0f, 0.0f, 0.0f});
    scene.get<ParticleEmitter>(steady).rate = 10.0f;
    ParticleEmitter& emitter = scene.get<ParticleEmitter>(puff);
    emitter.emitting     = false;
    emitter.burst        = 20;
    emitter.burstOnStart = false;
    emitter.lifetime     = {0.5f, 0.5f};
    scene.get<ParticleEmitter>(other) = emitter;

    HostChrome& chrome = game.engine().chrome();
    chrome.authoring           = true;
    chrome.effectPreview.roots = {puff};
    // Every frame then takes the longest step of a preview, a tenth of a second, however short the frame is.
    game.clock().setHostScale(1e9f);

    Watch& seen   = watch(game);
    int bursts    = 0;
    size_t before = 0;
    game.run(40, [&](int) {
        const size_t alive = particlesOf(seen, puff).size();
        CHECK((alive == 0 || alive == 20));
        bursts += before == 0 && alive == 20;
        before = alive;
        CHECK(particlesOf(seen, other).empty());
    }, 0);
    CHECK(!particlesOf(seen, steady).empty());

    // It lives for half a second and rests for a little more.
    CHECK(bursts >= 3);
    CHECK(emitter.burst == 20);
    CHECK(!emitter.bursting);
    CHECK(!emitter.started);
}

TEST("a particle moves under its acceleration and drag, and dies at the end of its life") {
    Game game;
    Scene& scene = game.scene();
    auto fire = [&](const glm::vec3& at, auto&& tune) {
        const EntityId id = addEmitter(scene, at);
        ParticleEmitter& emitter = scene.get<ParticleEmitter>(id);
        emitter.emitting = false;
        emitter.burst    = 1;
        emitter.shape    = EmitShape::Cone;
        emitter.angle    = 0.0f;
        tune(emitter);
        return id;
    };
    const EntityId falling = fire({0.0f, 0.0f, 0.0f}, [](ParticleEmitter& e) {
        e.speed        = {0.0f, 0.0f};
        e.acceleration = {0.0f, -2.0f, 0.0f};
    });
    const EntityId dragged = fire({5.0f, 0.0f, 0.0f}, [](ParticleEmitter& e) {
        e.speed = {4.0f, 4.0f};
        e.drag  = 1.0f;
    });
    const EntityId brief = fire({10.0f, 0.0f, 0.0f}, [](ParticleEmitter& e) { e.lifetime = {0.5f, 0.5f}; });

    Watch& seen = watch(game);
    size_t briefAt29 = 0;
    game.run(61, [&](int frame) {
        if (frame == 30) briefAt29 = particlesOf(seen, brief).size();
    });

    // Born in the frame after the burst, so it is now one second old.
    REQUIRE(particlesOf(seen, falling).size() == 1);
    const Particle& drop = particlesOf(seen, falling)[0];
    CHECK_NEAR(drop.age, 1.0f, 1e-4f);
    CHECK_NEAR(drop.velocity, glm::vec3(0.0f, -2.0f, 0.0f), 1e-3f);
    CHECK_NEAR(drop.position.y, -1.0f, 0.03f);
    REQUIRE(particlesOf(seen, dragged).size() == 1);
    // With drag, the particle keeps exp(-1) of its speed each second.
    CHECK_NEAR(particlesOf(seen, dragged)[0].velocity, glm::vec3(0.0f, 4.0f * std::exp(-1.0f), 0.0f), 0.02f);
    CHECK(briefAt29 == 1);
    CHECK(particlesOf(seen, brief).empty());
}

TEST("a particle that the air drags comes to the wind's speed, by its emitter's share of the wind, and one without drag flies as in still air") {
    Game game;
    Scene& scene = game.scene();
    scene.environment().weather.windSpeed     = 6.0f;
    scene.environment().weather.windDirection = 90.0f;
    scene.environment().weather.gusts         = 0.0f;
    const auto fire = [&](float x, float drag, float share) {
        const EntityId id = addEmitter(scene, {x, 0.0f, 0.0f});
        ParticleEmitter& emitter = scene.get<ParticleEmitter>(id);
        emitter.emitting = false;
        emitter.burst    = 1;
        emitter.speed    = {0.0f, 0.0f};
        emitter.drag     = drag;
        emitter.wind     = share;
        return id;
    };
    const EntityId smoke  = fire(0.0f, 1.0f, 1.0f);
    const EntityId indoor = fire(5.0f, 1.0f, 0.0f);
    const EntityId spark  = fire(10.0f, 0.0f, 1.0f);
    Watch& seen = watch(game);
    game.run(61);
    for (const EntityId id : {smoke, indoor, spark}) REQUIRE(particlesOf(seen, id).size() == 1);
    // One second old, so the air has taken all but exp(-1) of the difference.
    CHECK_NEAR(particlesOf(seen, smoke)[0].velocity, glm::vec3(6.0f * (1.0f - std::exp(-1.0f)), 0.0f, 0.0f), 0.03f);
    CHECK(particlesOf(seen, indoor)[0].velocity == glm::vec3(0.0f));
    CHECK(particlesOf(seen, spark)[0].velocity == glm::vec3(0.0f));
}

TEST("each emission shape bears its particles inside it or on its surface, leaving the way it says") {
    Game game;
    Scene& scene = game.scene();
    std::vector<std::function<void(const Particle&)>> checks;
    auto shape = [&](
        EmitShape kind,
        bool surface,
        auto&& tune,
        const glm::quat& turn = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)
    ) {
        const EntityId id = addEmitter(scene, glm::vec3(0.0f), turn);
        ParticleEmitter& emitter = scene.get<ParticleEmitter>(id);
        emitter.emitting    = false;
        emitter.burst       = 200;
        emitter.shape       = kind;
        emitter.fromSurface = surface;
        emitter.radius      = 2.0f;
        emitter.angle       = glm::radians(30.0f);
        emitter.halfExtents = {1.0f, 2.0f, 3.0f};
        tune(emitter);
        return id;
    };
    const auto none = [](ParticleEmitter&) {};
    const EntityId ball    = shape(EmitShape::Sphere, false, none);
    const EntityId shell   = shape(EmitShape::Sphere, true, none);
    const EntityId dome    = shape(EmitShape::Hemisphere, false, none);
    const EntityId cone    = shape(EmitShape::Cone, false, none);
    const EntityId rim     = shape(EmitShape::Cone, true, none);
    const EntityId box     = shape(EmitShape::Box, false, none);
    const EntityId boxSkin = shape(EmitShape::Box, true, none);
    const EntityId disc    = shape(EmitShape::Disc, false, none);
    const EntityId point   = shape(EmitShape::Point, false, none);
    // This cone is turned to point along +Z.
    const glm::quat forward = glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    const EntityId turned   = shape(EmitShape::Cone, false, none, forward);

    Watch& seen = watch(game);
    game.run(2);

    const float slack   = 1e-4f;
    const float cosCone = std::cos(glm::radians(30.0f));
    const auto each = [&](EntityId id, auto&& check) {
        const std::vector<Particle>& born = particlesOf(seen, id);
        CHECK(born.size() == 200);
        for (const Particle& p : born) check(birthOf(p), glm::normalize(p.velocity));
    };
    each(ball, [&](glm::vec3 at, glm::vec3 way) {
        CHECK(glm::length(at) <= 2.0f + slack);
        if (glm::length(at) > 0.01f) CHECK(glm::dot(way, glm::normalize(at)) > 0.999f);
    });
    each(shell, [&](glm::vec3 at, glm::vec3) { CHECK_NEAR(glm::length(at), 2.0f, 1e-3f); });
    each(dome, [&](glm::vec3 at, glm::vec3 way) {
        CHECK(at.y >= -slack);
        CHECK(glm::length(at) <= 2.0f + slack);
        CHECK(way.y >= -slack);
    });
    each(cone, [&](glm::vec3 at, glm::vec3 way) {
        CHECK(std::fabs(at.y) < slack);
        CHECK(glm::length(glm::vec2(at.x, at.z)) <= 2.0f + slack);
        CHECK(way.y >= cosCone - slack);
    });
    each(rim, [&](glm::vec3 at, glm::vec3) { CHECK_NEAR(glm::length(glm::vec2(at.x, at.z)), 2.0f, 1e-3f); });
    each(box, [&](glm::vec3 at, glm::vec3 way) {
        CHECK(glm::all(glm::lessThanEqual(glm::abs(at), glm::vec3(1.0f, 2.0f, 3.0f) + slack)));
        CHECK(way.y >= cosCone - slack);
    });
    each(boxSkin, [&](glm::vec3 at, glm::vec3) {
        const glm::vec3 out = glm::abs(at) / glm::vec3(1.0f, 2.0f, 3.0f);
        CHECK_NEAR(std::max({out.x, out.y, out.z}), 1.0f, 1e-3f);
    });
    each(disc, [&](glm::vec3 at, glm::vec3 way) {
        CHECK(std::fabs(at.y) < slack);
        CHECK(glm::length(at) <= 2.0f + slack);
        CHECK(std::fabs(way.y) < slack);
        if (glm::length(at) > 0.01f) CHECK(glm::dot(way, glm::normalize(at)) > 0.999f);
    });
    int down = 0;
    each(point, [&](glm::vec3 at, glm::vec3 way) {
        CHECK(glm::length(at) < slack);
        down += way.y < 0.0f;
    });
    CHECK(down > 50);
    each(turned, [&](glm::vec3 at, glm::vec3 way) {
        CHECK(std::fabs(at.z) < slack);
        CHECK(way.z >= cosCone - slack);
    });
}

TEST("an emitter bears the same particles, bit for bit, whatever other emitters run beside it") {
    // Each draws from a generator of its own. With one shared, the other's draws would move what this one draws from the second frame on.
    auto run = [](bool beside, std::vector<Particle>& out) {
        Game game;
        const EntityId id = addEmitter(game.scene());
        game.scene().get<ParticleEmitter>(id).rate  = 50.0f;
        game.scene().get<ParticleEmitter>(id).speed = {1.0f, 3.0f};
        if (beside) game.scene().get<ParticleEmitter>(addEmitter(game.scene(), glm::vec3(5.0f))).rate = 70.0f;
        Watch& seen = watch(game);
        game.run(30);
        out = particlesOf(seen, id);
    };
    std::vector<Particle> alone, together;
    run(false, alone);
    run(true, together);

    REQUIRE(alone.size() == together.size());
    REQUIRE(!alone.empty());
    bool same = true;
    for (size_t i = 0; i < alone.size(); ++i) {
        same = same && alone[i].position == together[i].position && alone[i].velocity == together[i].velocity;
    }
    CHECK(same);
}

TEST("a one-off effect goes, with everything under it, once its last particle dies, and one never fired stays") {
    Game game;
    Scene& scene = game.scene();
    const EntityId puff = addEmitter(scene);
    ParticleEmitter& emitter = scene.get<ParticleEmitter>(puff);
    emitter.emitting         = false;
    emitter.burst            = 10;
    emitter.lifetime         = {0.5f, 0.5f};
    emitter.destroyWhenSpent = true;
    const EntityId spark = scene.createEntity();
    scene.add(spark, Transform{});
    HierarchyOperations::setParent(scene, spark, puff);
    const EntityId waiting = addEmitter(scene);
    scene.get<ParticleEmitter>(waiting).emitting         = false;
    scene.get<ParticleEmitter>(waiting).burst            = 10;
    scene.get<ParticleEmitter>(waiting).burstOnStart     = false;
    scene.get<ParticleEmitter>(waiting).destroyWhenSpent = true;

    bool aliveAt20 = false;
    game.run(60, [&](int frame) {
        if (frame == 20) aliveAt20 = scene.isAlive(puff);
    });

    CHECK(aliveAt20);
    CHECK(!scene.isAlive(puff));
    CHECK(!scene.isAlive(spark));
    CHECK(scene.isAlive(waiting));
}

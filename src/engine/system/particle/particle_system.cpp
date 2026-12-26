#define VKM_LOG_CATEGORY "PARTICLE"

#include "system/particle/particle_system.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_log/logger.h"
#include "vkm_physics/part.h"
#include "vkm_platform/threading/thread_pool.h"

#include "core/clock.h"
#include "core/frame/hidden_set.h"
#include "core/frame/weather/weather_data.h"
#include "core/host_chrome.h"
#include "base/math/random.h"
#include "base/math/rotation.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "system/physics/query.h"

#include "base/profiler.h"

namespace Vkm::Engine {

namespace {

glm::vec3 anyDirection(Math::Rng& rng) {
    const float z   = rng.nextFloat(-1.0f, 1.0f);
    const float phi = rng.nextFloat(0.0f, glm::two_pi<float>());
    const float r   = std::sqrt(std::max(1.0f - z * z, 0.0f));
    return {r * std::cos(phi), z, r * std::sin(phi)};
}

glm::vec3 discPoint(Math::Rng& rng, float radius, bool rim) {
    const float r   = rim ? radius : radius * std::sqrt(rng.nextFloat());
    const float phi = rng.nextFloat(0.0f, glm::two_pi<float>());
    return {r * std::cos(phi), 0.0f, r * std::sin(phi)};
}

glm::vec3 boxPoint(Math::Rng& rng, const glm::vec3& half, bool surface) {
    // Drawn one by one, because the compiler chooses the order of a constructor's arguments, and the order decides what a seed gives.
    const float x = rng.nextFloat(-half.x, half.x);
    const float y = rng.nextFloat(-half.y, half.y);
    const float z = rng.nextFloat(-half.z, half.z);
    glm::vec3 p(x, y, z);
    if (!surface) return p;
    const glm::vec3 area(half.y * half.z, half.x * half.z, half.x * half.y);
    const float pick = rng.nextFloat(0.0f, area.x + area.y + area.z);
    const int axis   = pick < area.x ? 0 : pick < area.x + area.y ? 1 : 2;
    p[axis] = rng.nextBool() ? half[axis] : -half[axis];
    return p;
}

glm::vec3 withinAngleOfUp(Math::Rng& rng, float angle) {
    if (angle <= 0.0f) return {0.0f, 1.0f, 0.0f};
    const float cosAngle = std::cos(std::min(angle, glm::pi<float>()));
    const float y        = rng.nextFloat(cosAngle, 1.0f);
    const float phi      = rng.nextFloat(0.0f, glm::two_pi<float>());
    const float r        = std::sqrt(std::max(1.0f - y * y, 0.0f));
    return {r * std::cos(phi), y, r * std::sin(phi)};
}

struct Birth {
    glm::vec3 point{0.0f};
    glm::vec3 direction{0.0f, 1.0f, 0.0f};
};

// The order of the draws is part of the result.
Birth birthOf(const ParticleEmitter& emitter, Math::Rng& rng) {
    const float radius = std::max(emitter.radius, 0.0f);
    Birth birth;
    switch (emitter.shape) {
        case EmitShape::Point:
            birth.direction = anyDirection(rng);
            break;
        case EmitShape::Sphere:
        case EmitShape::Hemisphere: {
            birth.direction = anyDirection(rng);
            if (emitter.shape == EmitShape::Hemisphere) birth.direction.y = std::abs(birth.direction.y);
            const float r = emitter.fromSurface ? radius : radius * std::cbrt(rng.nextFloat());
            birth.point = birth.direction * r;
            break;
        }
        case EmitShape::Cone:
            birth.point     = discPoint(rng, radius, emitter.fromSurface);
            birth.direction = withinAngleOfUp(rng, emitter.angle);
            break;
        case EmitShape::Box:
            birth.point     = boxPoint(
                rng,
                glm::max(emitter.halfExtents, glm::vec3(0.0f)),
                emitter.fromSurface
            );
            birth.direction = withinAngleOfUp(rng, emitter.angle);
            break;
        case EmitShape::Disc: {
            birth.point = discPoint(rng, radius, emitter.fromSurface);

            const float out = glm::length(birth.point);
            birth.direction = out > 1e-6f ? birth.point / out : discPoint(rng, 1.0f, true);
            break;
        }
        case EmitShape::Count:
            break;
    }
    return birth;
}

glm::mat3 rotationOf(const glm::mat4& model) { return glm::mat3_cast(Math::worldRotationOf(model)); }

constexpr float BACK_OFF = 1e-3f;  ///< How far a particle that hit a surface is moved off it, in meters.
static_assert(
    BACK_OFF > Physics::MAX_EXTENT * std::numeric_limits<float>::epsilon(),
    "a particle set off a surface leaves it, anywhere a body may be"
);

constexpr float MAX_PREVIEW_STEP = 0.1f;  ///< The longest step of a preview, in seconds.

float rateOf(float rate) { return std::isfinite(rate) ? std::max(rate, 0.0f) : 0.0f; }

constexpr float SWIRL_REACH = 1.5f;  ///< The largest value that swirlAt() gives on any axis.

constexpr std::array<double, 6> SWIRL_RATES = {1.3, -0.7, 0.9, 1.1, -1.1, 0.5};  ///< How fast each of the six waves in swirlAt() moves, in radians per second.

// Wrapped to one turn so that a float keeps its precision.
std::array<float, 6> swirlPhases(double seconds) {
    std::array<float, 6> phase{};
    for (size_t k = 0; k < phase.size(); ++k) {
        phase[k] = static_cast<float>(std::fmod(SWIRL_RATES[k] * seconds, glm::two_pi<double>()));
    }
    return phase;
}

// A flow without divergence, so that it gathers particles nowhere.
glm::vec3 swirlAt(const glm::vec3& position, const std::array<float, 6>& phase) {
    // Each axis depends only on the other two, which makes the divergence zero.
    const glm::vec3& q = position;
    return {
        std::sin(q.y + phase[0]) + 0.5f * std::sin(1.9f * q.z + phase[1]),
        std::sin(q.z + phase[2]) + 0.5f * std::sin(2.1f * q.x + phase[3]),
        std::sin(q.x + phase[4]) + 0.5f * std::sin(1.7f * q.y + phase[5]),
    };
}

float previewSeconds(const FrameContext& ctx) {
    if (ctx.chrome.effectPreview.paused) return 0.0f;
    return std::min(ctx.clock.deltaTime() * ctx.clock.hostScale(), MAX_PREVIEW_STEP);
}

bool isUnder(const Scene& scene, const std::vector<EntityId>& roots, EntityId id) {
    bool under = false;
    HierarchyOperations::forSelfAndAncestors(scene, id, [&](EntityId at) {
        under = std::find(roots.begin(), roots.end(), at) != roots.end();
        return !under;
    });
    return under;
}

uint32_t dueSpawns(LiveParticles::Pool& pool, const ParticleEmitter& emitter, float meters, float dt) {
    pool.spawnAccumulator += rateOf(emitter.rate) * dt;
    pool.meterAccumulator += rateOf(emitter.ratePerMeter) * meters;
    const auto byTime     = static_cast<uint32_t>(pool.spawnAccumulator);
    const auto byDistance = static_cast<uint32_t>(pool.meterAccumulator);
    pool.spawnAccumulator -= static_cast<float>(byTime);
    pool.meterAccumulator -= static_cast<float>(byDistance);
    return byTime + byDistance;
}

// The newest point is where the particle was before the step, never on it.
void advanceTrail(Particle& p, glm::vec3* trail, const glm::vec3& from, float every, float dt) {
    constexpr uint32_t POINTS = LiveParticles::TRAIL_POINTS;
    p.trailClock += dt;
    if (p.trailClock < every) return;
    p.trailClock = std::fmod(p.trailClock, every);
    std::copy_backward(trail, trail + POINTS - 1, trail + POINTS);
    trail[0]     = from;
    p.trailCount = std::min(p.trailCount + 1, POINTS);
}

// How fast the air moves round the emitter. Its particles share it, as few drift far apart.
glm::vec3 airAt(const Scene& scene, const ParticleEmitter& emitter, const glm::vec3& here) {
    const WeatherData* weather = scene.findState<WeatherData>();
    if (!weather || !weather->wind.blows()) return glm::vec3(0.0f);
    const glm::vec2 wind = emitter.wind * weather->wind.at({here.x, here.z});
    return {wind.x, 0.0f, wind.y};
}

Math::AABB travelBounds(
    const ParticleEmitter& emitter,
    const glm::vec3& air,
    const LiveParticles::Pool& pool,
    float dt
) {
    glm::vec3 fastest = glm::abs(air);
    Math::AABB around{pool.particles.front().position, pool.particles.front().position};
    for (const Particle& p : pool.particles) {
        around.expand(p.position);
        fastest = glm::max(fastest, glm::abs(p.velocity));
    }
    const float     swirl = SWIRL_REACH * std::max(emitter.turbulence, 0.0f);
    const glm::vec3 pull  = glm::abs(emitter.acceleration) + swirl;
    const glm::vec3 grow  = (fastest + pull * dt) * dt + BACK_OFF;
    return {around.min - grow, around.max + grow};
}

// No hit for a particle that starts inside a body, so that it can leave it.
std::optional<RayHit> firstHit(const QueryParts& struck, const glm::vec3& from, const glm::vec3& to) {
    const glm::vec3 travel = to - from;
    const std::optional<RayHit> hit = struck.raycast(from, travel, glm::length(travel));
    if (!hit || hit->distance <= 0.0f) return std::nullopt;
    return hit;
}

// A particle that rests on a body falls back onto it in every step. Such a hit does not count against its lifetime.
void bounce(
    Particle& p,
    const RayHit& hit,
    const glm::vec3& acceleration,
    const ParticleEmitter& emitter,
    float dt
) {
    const float into    = glm::dot(p.velocity, hit.normal);
    const float pull    = std::max(-glm::dot(acceleration, hit.normal), 0.0f);
    const float settled = 2.0f * (std::sqrt(2.0f * pull * BACK_OFF) + pull * dt);
    const bool  counts  = -into > settled;

    p.position = hit.point + hit.normal * BACK_OFF;
    if (into < 0.0f) p.velocity -= (1.0f + std::max(emitter.bounce, 0.0f)) * into * hit.normal;
    if (counts) p.age += std::max(emitter.lifeLostOnHit, 0.0f) * p.lifetime;
}

void carry(LiveParticles::Pool& pool, const glm::vec3& way) {
    if (way == glm::vec3(0.0f)) return;
    for (Particle& particle : pool.particles) particle.position += way;
    for (glm::vec3& point : pool.trails)      point += way;
}

void dropParticles(LiveParticles::Pool& pool) {
    pool.particles.clear();
    pool.trails.clear();
    pool.placed = false;
    pool.lasts  = 0.0f;
}

} // namespace

void ParticleSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("ParticleSystem");
    Scene& scene = ctx.scene;
    ctx.particles = &m_live;

    // A new world uses the same entity slots.
    if (scene.epoch() != m_epoch) {
        m_epoch = scene.epoch();
        restart();
    }

    const HostChrome::EffectPreview& preview = ctx.chrome.effectPreview;
    const bool previewing = ctx.clock.simDelta() <= 0.0f && ctx.chrome.authoring && preview.playing;
    if (previewing != m_previewing || (previewing && preview.restarts != m_previewRestarts)) {
        restart();
        m_previewing      = previewing;
        m_previewRestarts = preview.restarts;
    }
    const float dt = previewing ? previewSeconds(ctx) : ctx.clock.simDelta();
    if (dt <= 0.0f) {
        for (auto& [slot, pool] : m_live.pools) {
            // A move while nothing is simulated is no travel of the emitter's.
            pool.placed = false;
            if (isHidden(ctx.hidden, pool.emitter)) dropParticles(pool);
        }
        return;
    }
    ++m_step;
    m_time += dt;

    // The pools are made here, so that the emitters can run on any thread.
    m_running.clear();
    scene.forEach<ParticleEmitter, Transform>(
        [&](EntityId id, ParticleEmitter& emitter, const Transform& transform) {
            const bool chosen = previewing && isUnder(scene, preview.roots, id);
            if (previewing && !preview.all && !chosen) return;
            LiveParticles::Pool& pool = m_live.pools[id.slot()];
            if (pool.emitter != id) {
                pool         = LiveParticles::Pool{};
                pool.emitter = id;
                pool.rng.seed(SEED, (static_cast<uint64_t>(id.generation()) << 32) | id.slot());
            }
            pool.seen = m_step;
            m_running.push_back({id, &emitter, &transform, &pool, chosen, false});
        }
    );
    if (m_struck.size() < m_running.size()) m_struck.resize(m_running.size());
    Platform::parallelFor(m_running.size(), [&](size_t i) { runEmitter(ctx, m_running[i], m_struck[i], dt); });

    // An emitter may already be gone with a parent that was finished too.
    for (const Running& run : m_running) {
        if (run.spent && scene.isAlive(run.id)) scene.destroyEntity(run.id);
    }

    // The emitters that are gone or not previewed.
    for (auto it = m_live.pools.begin(); it != m_live.pools.end();) {
        if (it->second.seen != m_step) it = m_live.pools.erase(it);
        else                            ++it;
    }
}

void ParticleSystem::restart() {
    m_live.pools.clear();
    m_time = 0.0;
}

void ParticleSystem::runEmitter(FrameContext& ctx, Running& run, QueryParts& struck, float dt) const {
    const EntityId id = run.id;
    ParticleEmitter& emitter = *run.emitter;
    LiveParticles::Pool& pool = *run.pool;

    if (isHidden(ctx.hidden, id)) {
        dropParticles(pool);
        run.spent = retire(emitter, pool, dt);
        return;
    }

    // A teleport is no travel: nothing is born along its way, nor at its speed.
    const EntityId carrier = HierarchyOperations::findInSelfOrAncestors<Rigidbody>(ctx.scene, id);
    const Rigidbody* body  = ctx.scene.tryGet<Rigidbody>(carrier);
    const uint8_t jumps    = body ? body->teleports : uint8_t{0};
    if (std::exchange(pool.teleports, jumps) != jumps) pool.placed = false;

    const glm::mat4 model = resolvedWorldMatrix(ctx.scene, id, *run.transform);
    const glm::vec3 here  = glm::vec3(model[3]);
    const glm::vec3 moved = pool.placed ? here - pool.lastOrigin : glm::vec3(0.0f);
    const glm::vec3 from  = pool.placed ? pool.lastOrigin : here;
    const Origin    origin{here, rotationOf(model), moved / dt * emitter.inheritVelocity};

    carry(pool, moved * emitter.follow);
    if (m_unseen) pool.lasts -= dt;
    else          step(ctx, id, emitter, airAt(ctx.scene, emitter, here), pool, struck, dt);
    pool.lastOrigin = here;
    pool.placed     = true;
    bool fits = fireBurst(run, origin);

    // Each starts where the emitter was when the particle was due, with the age it has by now. What does not fit is dropped.
    const uint32_t due = emitter.emitting ? dueSpawns(pool, emitter, glm::length(moved), dt) : 0u;
    for (uint32_t i = 0; fits && i < due; ++i) {
        const float share = (static_cast<float>(i) + 1.0f) / static_cast<float>(due);
        Origin along = origin;
        along.position = glm::mix(from, here, share + (1.0f - share) * emitter.follow);
        fits           = spawn(pool, emitter, along, (1.0f - share) * dt);
    }
    if (!fits && !std::exchange(pool.toldFull, true)) {
        LOG_WARNING(
            "Emitter %s holds %u particles, the most that one may: no more are born until some die",
            described(ctx.scene, id).c_str(),
            ParticleEmitter::MAX_PARTICLES
        );
    }

    run.spent = retire(emitter, pool, dt);
}

void ParticleSystem::step(
    FrameContext& ctx,
    EntityId id,
    const ParticleEmitter& emitter,
    const glm::vec3& air,
    LiveParticles::Pool& pool,
    QueryParts& struck,
    float dt
) const {
    constexpr uint32_t POINTS = LiveParticles::TRAIL_POINTS;
    const bool trails = emitter.render == ParticleRender::Trail;
    const float damping    = std::exp(-std::max(emitter.drag, 0.0f) * dt);
    const float scale      = std::max(emitter.turbulenceScale, 1e-3f);
    const float trailEvery = std::max(emitter.trailLength, 1e-3f) / static_cast<float>(POINTS);
    if (emitter.collide && !pool.particles.empty()) {
        QueryFilter filter;
        filter.ignore = id;
        struck.gather(ctx.scene, filter, travelBounds(emitter, air, pool, dt));
    }

    // The emitter was just switched to trails.
    if (trails && pool.trails.size() != pool.particles.size() * POINTS) {
        pool.trails.assign(pool.particles.size() * POINTS, glm::vec3(0.0f));
        for (Particle& p : pool.particles) p.trailCount = 0;
    }

    const std::array<float, 6> swirl = swirlPhases(m_time);
    size_t alive = 0;
    for (size_t i = 0; i < pool.particles.size(); ++i) {
        Particle p = pool.particles[i];
        glm::vec3* trail = trails ? pool.trails.data() + i * POINTS : nullptr;

        glm::vec3 acceleration = emitter.acceleration;
        if (emitter.turbulence > 0.0f) {
            acceleration += emitter.turbulence * swirlAt(p.position / scale, swirl);
        }
        p.velocity = air + (p.velocity + acceleration * dt - air) * damping;

        const glm::vec3 from = p.position;
        p.position += p.velocity * dt;
        p.age      += dt;
        const std::optional<RayHit> hit = emitter.collide
            ? firstHit(struck, from, p.position)
            : std::nullopt;
        if (hit) bounce(p, *hit, acceleration, emitter, dt);
        if (p.age >= p.lifetime) continue;

        if (trails) advanceTrail(p, trail, from, trailEvery, dt);
        else        p.trailCount = 0;

        // Kept in the order in which they were made.
        if (alive != i && trails) std::copy(trail, trail + POINTS, pool.trails.data() + alive * POINTS);
        pool.particles[alive++] = p;
    }
    pool.particles.resize(alive);
    pool.trails.resize(trails ? alive * POINTS : 0);
}

bool ParticleSystem::fireBurst(const Running& run, const Origin& origin) const {
    ParticleEmitter& emitter  = *run.emitter;
    LiveParticles::Pool& pool = *run.pool;
    if (m_previewing) {
        // Noted in the pool, because a preview changes nothing in the scene.
        if (!run.chosen || std::exchange(pool.previewFired, true)) return true;
    } else {
        if (emitter.burstOnStart && !emitter.started) {
            emitter.started  = true;
            emitter.bursting = true;
        }
        if (!std::exchange(emitter.bursting, false)) return true;
    }
    for (uint32_t i = 0; i < emitter.burst; ++i) {
        if (!spawn(pool, emitter, origin, 0.0f)) return false;
    }
    return true;
}

bool ParticleSystem::spawn(
    LiveParticles::Pool& pool,
    const ParticleEmitter& emitter,
    const Origin& origin,
    float age
) const {
    if (pool.particles.size() >= ParticleEmitter::MAX_PARTICLES) return false;

    if (m_unseen) {
        pool.lasts = std::max(pool.lasts, emitter.lifetime.max - age);
        pool.fired = true;
        return true;
    }
    Math::Rng& rng    = pool.rng;
    const Birth birth = birthOf(emitter, rng);
    Particle p;
    p.position = origin.position + origin.frame * birth.point;
    p.velocity = origin.frame * birth.direction * emitter.speed.draw(rng) + origin.velocity;
    p.lifetime = std::max(emitter.lifetime.draw(rng), 1e-3f);
    p.size     = std::max(emitter.size.draw(rng), 0.0f);
    p.angle    = emitter.rotation.draw(rng);
    p.spin     = emitter.spin.draw(rng);
    if (emitter.randomFrame) {
        p.frame = static_cast<uint32_t>(rng.nextInt(0, static_cast<int>(sheetFrames(emitter)) - 1));
    }
    p.age = std::min(age, p.lifetime * 0.5f);
    // No ray has tested the way, so a particle that collides could pass through a body.
    if (!emitter.collide) p.position += p.velocity * p.age;

    pool.particles.push_back(p);
    if (emitter.render == ParticleRender::Trail) {
        pool.trails.resize(pool.particles.size() * LiveParticles::TRAIL_POINTS, p.position);
    }
    pool.fired = true;
    return true;
}

bool ParticleSystem::retire(const ParticleEmitter& emitter, LiveParticles::Pool& pool, float dt) const {
    // One that has never fired may still wait for code to set its `bursting`.
    const bool goesOn = emitter.emitting || emitter.bursting;
    const bool spent  = pool.fired && !goesOn && pool.particles.empty() && pool.lasts <= 0.0f;
    if (!m_previewing) return emitter.destroyWhenSpent && spent;
    pool.previewRest = spent ? pool.previewRest + dt : 0.0f;
    if (pool.previewRest >= PREVIEW_REST) {
        pool.previewFired = false;
        pool.fired        = false;
        pool.previewRest  = 0.0f;
    }
    return false;
}

} // namespace Vkm::Engine

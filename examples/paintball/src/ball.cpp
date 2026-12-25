#include "ball.h"

#include <algorithm>
#include <utility>

#include "base/math/curve.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/settings/physics_settings.h"
#include "system/physics/query.h"

#include "match.h"

using namespace Vkm::Engine;

namespace Paintball {

void Ball::fly(EntityId shooter, const Shot& fired, uint32_t number, const glm::vec4& paint) {
    m_shooter  = shooter;
    m_shot     = fired;
    m_number   = number;
    m_shownOff = worldPosition() - fired.from;
    m_paint    = paint;
    if (ParticleEmitter* trail = tryGet<ParticleEmitter>()) {
        for (Math::GradientKey& key : trail->color.keys) key.color *= paint;
    }
}

// Each tick judges one more stretch of the arc, so that what the ball strikes is known before a frame draws it there.
void Ball::onFixedUpdate(float dt) {
    // It goes with a shooter who leaves.
    if (!scene().isAlive(m_shooter)) {
        destroy();
        return;
    }
    const float start = std::exchange(m_judged, m_judged + dt);
    if (m_strike || start >= flightSeconds) return;

    const glm::vec3 gravity = scene().physics().gravity;
    const glm::vec3 from    = m_shot.at(start, gravity);
    const glm::vec3 way     = m_shot.at(m_judged, gravity) - from;
    QueryFilter filter;
    filter.ignore     = m_shooter;
    filter.hitDynamic = isSimulated(m_shooter);
    {
        // The others stand where the shooter saw them as they gave this tick's command, so a runner is led by what is seen.
        const NetSession::Rewind rewound = net().rewind(m_shooter);
        const std::optional<RayHit> hit  = raycast(scene(), from, way, glm::length(way), filter);
        if (!hit) return;
        // Kept in the frame of what it struck, so every end lays the paint there on it, wherever it is by then.
        const glm::mat4 toFrame = HierarchyOperations::spaceOf(scene(), hit->entity).fromWorld;
        const float     seconds = start + dt * hit->distance / glm::length(way);
        m_strike = Strike{m_number, hit->entity, seconds, toFrame * glm::vec4(hit->point, 1.0f), glm::mat3(toFrame) * hit->normal};
    }
    // A ball on a player the match does not count lays no paint.
    const Match* match = findInScene<Match>();
    const bool paints  = !has<Player>(m_strike->struck) || (match && match->counts(m_strike->struck));
    if (!paints) m_strike->normal = glm::vec3(0.0f);
    if (isAuthority()) count();
}

void Ball::onUpdate(float) {
    if (!isSimulated(m_shooter)) hear();
    // The stretch judged last is drawn as the clock passes through it. An end that awaits the server's word draws it a tick later still, so that the word is there before the ball.
    const float behind = clock().fixedStep() * (isSimulated(m_shooter) ? 1.0f : 2.0f);
    const float age    = std::max(0.0f, m_judged - behind + clock().secondsPastTick());
    // The frame before drew it where it landed, or it is lost.
    if (m_landed || (!m_strike && age >= flightSeconds)) {
        destroy();
        return;
    }

    m_landed = m_strike && age >= m_strike->seconds;
    // A server has nobody to show it to.
    if (net().role() == NetRole::Server) return;

    const float flown = m_landed ? m_strike->seconds : age;
    const float shown = settle > 0.0f ? std::max(0.0f, 1.0f - flown / settle) : 0.0f;
    Transform& at = get<Transform>();
    const glm::vec3 was = at.position;
    at.position = m_shot.at(flown, scene().physics().gravity) + m_shownOff * shown;
    if (m_landed) land();
    passBy(was, worldPosition());
}

// The server's word that the ball struck. Only a strike on what moves is sent, as every end finds one on the scenery by itself.
void Ball::count() {
    if (Match* match = findInScene<Match>()) match->paint(m_strike->struck, m_shooter);
    if (get<Rigidbody>(m_strike->struck).motion == Vkm::Physics::Motion::Dynamic) {
        Shots::keep(get<Shots>(m_shooter).strikes, *m_strike);
    }
    events().emit(*m_strike);
}

void Ball::hear() {
    const Shots* shots = tryGet<Shots>(m_shooter);
    if (!shots) return;
    for (const Strike& strike : shots->strikes) {
        if (strike.ball == m_number) m_strike = strike;
    }
}

// Heard once, where it passes nearest this end's player, unless it left from beside them.
void Ball::passBy(const glm::vec3& from, const glm::vec3& to) {
    const EntityId ear = camera();
    if (m_whooshed || !ear) return;
    const glm::vec3 head  = worldPosition(ear);
    const glm::vec3 along = to - from;
    const float lengthSq = glm::dot(along, along);
    const float reach    = lengthSq > 0.0f ? glm::dot(head - from, along) / lengthSq : 0.0f;
    const float share    = std::clamp(reach, 0.0f, 1.0f);
    const glm::vec3 nearest = from + along * share;
    if (glm::distance(nearest, head) > whooshReach || glm::distance(m_shot.from, head) <= whooshReach) return;
    playSoundAt(whoosh, nearest);
    m_whooshed = true;
}

// The paint goes where the ball struck, on the struck one as this end shows it now. A player this end does not hold has nowhere to wear it.
void Ball::land() {
    // Without paint to lay it ends where it struck, as a player who is just back in stands elsewhere by now.
    if (m_strike->normal == glm::vec3(0.0f) || !has<Transform>(m_strike->struck)) return;
    const glm::mat4 frame = HierarchyOperations::spaceOf(scene(), m_strike->struck).toWorld;
    const glm::vec3 point = frame * glm::vec4(m_strike->point, 1.0f);
    get<Transform>().position = point;
    if (has<Player>(m_strike->struck)) playSoundAt(thwack, point);
    const EntityId splatted = instantiateOn(splat, m_strike->struck, point, glm::mat3(frame) * m_strike->normal);
    keepNewest(splatted, SPLATS);

    if (Decal* stain = tryGet<Decal>(findPartWith<Decal>(splatted))) stain->color = glm::vec3(m_paint);
    if (ParticleEmitter* burst = tryGet<ParticleEmitter>(findPartWith<ParticleEmitter>(splatted))) {
        for (Math::GradientKey& key : burst->color.keys) key.color *= m_paint;
    }
}

} // namespace Paintball

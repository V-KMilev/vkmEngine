#include "ball.h"

#include <algorithm>

#include "base/math/curve.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/scene/transform.h"
#include "ecs/settings/physics_settings.h"

using namespace Vkm::Engine;

namespace Paintball {

void Ball::fly(const Shot& fired, const glm::vec3& shownAt, const glm::vec4& paint) {
    m_shot     = fired;
    m_shownOff = shownAt - fired.from;
    m_paint    = paint;
    if (ParticleEmitter* trail = tryGet<ParticleEmitter>()) {
        for (Math::GradientKey& key : trail->color.keys) key.color *= paint;
    }
}

void Ball::onUpdate(float dt) {
    m_age = std::min(m_age + dt, m_shot.flight);

    Transform& at = get<Transform>();
    const glm::vec3 was = at.position;
    const float shown = settle > 0.0f ? std::max(0.0f, 1.0f - m_age / settle) : 0.0f;
    at.position = m_shot.at(m_age, scene().physics().gravity) + m_shownOff * shown;
    passBy(was, at.position);
    if (m_age < m_shot.flight) return;
    land();
    destroy();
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

void Ball::land() {
    if (m_shot.normal == glm::vec3(0.0f)) return;
    // On a mover the Shot is in its frame. A player this end does not hold has nowhere to wear it.
    glm::mat4 frame(1.0f);
    if (m_shot.onMover) {
        if (!has<Transform>(m_shot.struck)) return;
        frame = HierarchyOperations::computeWorldMatrix(scene(), m_shot.struck);
    }
    const glm::vec3 point = frame * glm::vec4(m_shot.landed, 1.0f);
    if (has<Player>(m_shot.struck)) playSoundAt(thwack, point);
    const EntityId splatted = instantiateOn(splat, m_shot.struck, point, glm::mat3(frame) * m_shot.normal);
    keepNewest(splatted, SPLATS);

    if (Decal* stain = tryGet<Decal>(findPartWith<Decal>(splatted))) stain->color = glm::vec3(m_paint);
    if (ParticleEmitter* burst = tryGet<ParticleEmitter>(findPartWith<ParticleEmitter>(splatted))) {
        for (Math::GradientKey& key : burst->color.keys) key.color *= m_paint;
    }
}

} // namespace Paintball

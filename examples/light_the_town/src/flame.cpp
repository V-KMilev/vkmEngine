#include "flame.h"

#include <algorithm>

#include "base/math/axes.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/light.h"

#include "lamp.h"
#include "walker.h"
#include "wind.h"

using namespace Vkm::Engine;

namespace Town {

void Flame::onStart() {
    m_left = seconds;
    const EntityId fire = findPart("Fire");
    if (const Light* light = tryGet<Light>(fire)) {
        m_intensity = light->intensity;
        m_color     = light->color;
    }
    if (const ParticleEmitter* emitter = tryGet<ParticleEmitter>(fire)) {
        m_size = emitter->size;
        m_rise = emitter->acceleration;
    }
}

void Flame::onFixedUpdate(float dt) {
    const Walker* walker = findBehavior<Walker>();
    if (!walker || isCovered()) return;
    const EntityId fire   = findPart("Fire");
    const bool     wasOut = m_left <= 0.0f;

    // A gust drains it unless a body toward the wind gives the lee; cast() looks past the player it rides.
    const Wind* wind = findInScene<Wind>();
    const glm::vec3 into = wind ? -wind->toward() : glm::vec3(0.0f);
    bool gust = wind && wind->blowing() && !wasOut;
    if (gust && Math::hasDirection(into)) gust = !cast(worldPosition(fire), into, wind->shelter);
    if (gust && !m_blown) playSound(blown);
    m_blown = gust;

    bool nearLit = false;
    forEachBehavior<Lamp>([&](EntityId id, const Lamp& lamp) {
        nearLit = nearLit || (lamp.lit() && walker->inReach(id));
    });
    const float burn = (walker->sprinting() ? sprintBurn : 1.0f) + (gust ? wind->cost / wind->length : 0.0f);
    m_left = nearLit ? seconds : std::max(m_left - burn * dt, 0.0f);

    const bool out = m_left <= 0.0f;
    if (out != wasOut) playSound(out ? fizzle : catches);
    ParticleEmitter* smoke = tryGet<ParticleEmitter>(findPart("Smoke"));
    if (smoke && out && !wasOut) smoke->burst = smoke->maxParticles;

    // Smaller and redder as it burns down, and leaning in a gust.
    const float share = m_left / seconds;
    const float scale = out ? 0.0f : glm::mix(dying, 1.0f, share);
    if (Light* light = tryGet<Light>(fire)) {
        light->intensity = m_intensity * scale;
        light->color     = glm::mix(ember, m_color, share);
    }
    if (ParticleEmitter* emitter = tryGet<ParticleEmitter>(fire)) {
        emitter->emitting     = !out;
        emitter->size         = {m_size.min * scale, m_size.max * scale};
        emitter->acceleration = m_rise + (gust ? wind->toward() * lean : glm::vec3(0.0f));
    }
}

} // namespace Town

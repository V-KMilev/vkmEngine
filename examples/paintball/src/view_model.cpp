#include "view_model.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/math/axes.h"
#include "base/math/damp.h"
#include "ecs/component/animation/animation_end.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"

#include "marker.h"
#include "paint.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

constexpr float AIM_TIME  = 0.12f;  ///< Seconds after which an aim or a lowering, or its end, has a tenth of the way left.
constexpr float KICK_OUT  = 0.06f;  ///< Seconds a shot's kick takes to go out.
constexpr float KICK_BACK = 0.12f;  ///< Seconds it takes to come back.
constexpr float SWAY_RATE = 12.0f;  ///< How fast the sway eases back (Math::damp).

} // namespace

void ViewModel::onStart() {
    m_muzzle  = findPart(MUZZLE);
    m_puff    = findPartWith<ParticleEmitter>();
    m_sleeves = findPart("Sleeves");
    m_looked  = Math::computeForward(worldRotation(camera()));
}

void ViewModel::onUpdate(float dt) {
    const EntityId me = net().localEntity();
    const Player* player = tryGet<Player>(me);
    const Ammo* ammo = tryGet<Ammo>(me);
    const CharacterController* walk = tryGet<CharacterController>(me);
    const Marker* marker = findBehavior<Marker>(me);
    if (!player || !ammo || !walk || !marker) return;
    // The sleeves are the player's jersey.
    Mesh* sleeves = tryGet<Mesh>(m_sleeves);
    if (sleeves) sleeves->material = marker->palette.jerseys.of(player->paint);

    const bool out       = player->state == PlayerState::Out;
    const bool reloading = ammo->reloadEnds > 0.0;
    const bool lowered   = !marker->steady();
    if (out)            playAnimation(handsUp, DEFAULT_FADE, AnimationEnd::Hold);
    else if (reloading) playAnimation(reload, DEFAULT_FADE, AnimationEnd::Hold, marker->reloadTime);
    else                playBySpeed(walk->measuredSpeed);

    const float closing = Math::damp(std::log(10.0f) / AIM_TIME, dt);
    m_aim     = glm::mix(m_aim, held("Aim") && !out && !reloading && !lowered ? 1.0f : 0.0f, closing);
    m_lowered = glm::mix(m_lowered, lowered ? 1.0f : 0.0f, closing);
    if (Camera* lens = tryGet<Camera>(camera())) lens->zoom = glm::mix(1.0f, aimZoom, m_aim);
    // Whatever turned the look, the marker is left a share of the turn behind and catches up, the same at every frame rate.
    const glm::quat view = worldRotation(camera());
    const glm::vec3 was  = glm::inverse(view) * std::exchange(m_looked, Math::computeForward(view));
    m_sway += glm::vec2(-was.x, was.y) * sway * (1.0f - m_aim);
    m_sway = glm::clamp(m_sway, -glm::radians(swayMost), glm::radians(swayMost)) * (1.0f - Math::damp(SWAY_RATE, dt));
    if (m_sinceKick >= 0.0f) m_sinceKick += dt;
    // Out in KICK_OUT seconds and back in KICK_BACK: from 0 to 1 and back.
    const float rising = m_sinceKick < 0.0f ? 0.0f : std::min(1.0f, m_sinceKick / KICK_OUT);
    const float kicked = std::min(rising, std::max(0.0f, 1.0f - (m_sinceKick - KICK_OUT) / KICK_BACK));

    // While aiming a shot only pushes it back along the view, which moves every point of it away from the crosshair.
    const float tip = glm::radians(kickUp) * kicked * (1.0f - m_aim);
    const glm::quat rest(1.0f, 0.0f, 0.0f, 0.0f);
    Transform& at = get<Transform>();
    at.position = aimedAt * m_aim + loweredAt * m_lowered + glm::vec3(0.0f, 0.0f, kickBack * kicked);
    at.rotation = glm::slerp(rest, aimedTurn, m_aim) * glm::slerp(rest, loweredTurn, m_lowered)
        * glm::angleAxis(m_sway.x, Math::WORLD_UP)
        * glm::angleAxis(m_sway.y + tip, Math::WORLD_RIGHT);
}

void ViewModel::fired() {
    m_sinceKick = 0.0f;
    // A puff is as many particles as its emitter holds.
    if (ParticleEmitter* puff = tryGet<ParticleEmitter>(m_puff)) puff->burst = puff->maxParticles;
}

glm::vec3 ViewModel::muzzle() const {
    return m_muzzle ? worldPosition(m_muzzle) : worldPosition();
}

} // namespace Paintball

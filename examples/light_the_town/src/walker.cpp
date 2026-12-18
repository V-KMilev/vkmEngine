#include "walker.h"

#include "lamp.h"

using namespace Vkm::Engine;

namespace Town {

namespace {

// A footstep's loudness, and how much each one varies.
constexpr float STEP_VOLUME = 0.35f;
constexpr float STEP_SPREAD = 0.15f;

constexpr float DEEP = 1.8f;  ///< How far under the sea's surface the feet may go, in meters, before the player is put back where it started.

} // namespace

void Walker::onStart() {
    m_startPosition = get<Transform>().position;
    m_startRotation = get<Transform>().rotation;
    const EntityId rig = findPartWith<Animator>();
    subscribe([this, rig](const AnimationEvent& event) {
        if (event.entity == rig && event.marker == "footstep") playSound(footstep, STEP_VOLUME, STEP_SPREAD);
    });
}

void Walker::onFixedUpdate(float dt) {
    CharacterController* controller = tryGet<CharacterController>();
    if (!controller) return;

    const glm::vec3   feet = worldPosition();
    const WaterSample sea  = waterAt(feet);
    if (sea.wet && sea.surface - feet.y > DEEP) {
        get<Transform>().position = m_startPosition;
        get<Transform>().rotation = m_startRotation;
        if (Rigidbody* body = tryGet<Rigidbody>()) body->linearVelocity = glm::vec3(0.0f);
        return;
    }

    // Off the ground it holds the jump's last pose until it lands.
    if (controller->grounded) {
        playBySpeed(controller->measuredSpeed);
    } else {
        playAnimation(jumpClip, DEFAULT_FADE, AnimationEnd::Hold);
    }

    const float     speed = held("Run") ? runSpeed : walkSpeed;
    const glm::vec3 move  = alongView(axis("Move/Right"), axis("Move/Forward")) * speed;
    controller->moveInput = move;
    if (pressed("Jump")) controller->jumpRequested = true;
    if (pressed("Use")) {
        if (Lamp* lamp = lampInReach()) lamp->light();
    }

    // Turns the entity, forward -Z, toward where it goes.
    if (glm::dot(move, move) > 0.0f) {
        Transform& body = get<Transform>();
        const glm::quat ahead = Math::lookRotation(glm::normalize(move));
        body.rotation = glm::slerp(body.rotation, ahead, Math::damp(turnSpeed, dt));
    }
}

Lamp* Walker::lampInReach() {
    Lamp* nearest = nullptr;
    float best    = reach;
    forEachBehavior<Lamp>([&](EntityId id, Lamp& lamp) {
        const glm::vec3 to     = worldPosition(id) - worldPosition();
        const float     across = glm::length(glm::vec2(to.x, to.z));
        if (lamp.lit() || across > best) return;
        nearest = &lamp;
        best    = across;
    });
    return nearest;
}

} // namespace Town

#include "game.h"

#include "ecs/component/scene/transform.h"

// A source file may open the engine's names, which here reach this file alone.
using namespace Vkm::Engine;

namespace Game {

void Spinner::onStart() {
    LOG_INFO("Spinner on entity %u turns at %.0f degrees a second", entity().slot(), degreesPerSecond);
}

// On the tick, as anything that moves the world, and only where this end simulates it.
void Spinner::onFixedUpdate(float dt) {
    if (!isSimulated()) return;
    Transform* transform = tryGet<Transform>();
    if (!transform || glm::dot(spinAxis, spinAxis) <= glm::epsilon<float>()) return;

    const glm::quat spin = glm::angleAxis(glm::radians(degreesPerSecond * dt), glm::normalize(spinAxis));
    transform->rotation = glm::normalize(transform->rotation * spin);
}

void Spinner::onCollisionEnter(const Collision& hit) {
    LOG_INFO("Spinner hit by entity %u; turning the other way", hit.other.slot());
    degreesPerSecond = -degreesPerSecond;
}

} // namespace Game

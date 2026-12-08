#include "runner.h"

#include <string>
#include <vector>

#include "paint.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

// A body turns with its player's look but never tips.
glm::quat level(const glm::quat& view) {
    float yaw   = 0.0f;
    float pitch = 0.0f;
    Math::toYawPitch(Math::computeForward(view), yaw, pitch);
    return Math::fromYawPitch(yaw, 0.0f);
}

} // namespace

void Runner::onStart() {
    // Heard on the server, and offline at this end. A player takes the paint it names unless another shoots it.
    subscribe([this](const PlayerMessageEvent& said) {
        if (said.entity != entity()) return;
        PaintColor wanted = PaintColor::Red;
        const std::string name(said.bytes.begin(), said.bytes.end());
        if (!Reflect::enumFromNameChecked(name, wanted) || isWorn(scene(), wanted)) return;
        get<Paint>().color        = wanted;
        keptPaints()[said.player] = wanted;
    });
}

void Runner::onUpdate(float) {
    // At every end, by the speed the body moves at.
    if (const Rigidbody* body = tryGet<Rigidbody>()) {
        playBySpeed(glm::length(glm::vec2(body->linearVelocity.x, body->linearVelocity.z)));
    }
    if (!isMine()) return;

    // A choice is said once, as a message that names the paint. The server answers in the replicated Paint.
    for (const PaintColor paint : PAINTS) {
        const std::string name = Reflect::enumName(paint);
        if (!pressed("Paint/" + name)) continue;
        const std::vector<uint8_t> said(name.begin(), name.end());
        net().sendMessage(said.data(), said.size());
    }
}

void Runner::onFixedUpdate(float) {
    // Before the body first turns to the view, or the camera's old facing would turn it from its spawn point's.
    if (isMine() && !m_viewTaken) takeView();
    CharacterController* walk = tryGet<CharacterController>();
    if (!walk || !isSimulated()) return;
    walk->moveInput = alongView(axis("Move/Right"), axis("Move/Forward")) * runSpeed;
    if (pressed("Jump")) walk->jumpRequested = true;
    get<Transform>().rotation = level(command().view);
}

void Runner::takeView() {
    FollowCamera* follow = scene().tryGet<FollowCamera>(camera());
    if (!follow) return;
    follow->target = findPart(EYE);
    scene().get<Transform>(camera()).rotation = level(worldRotation());
    for (const EntityId part : HierarchyOperations::collectSubtree(scene(), entity())) {
        if (Mesh* mesh = scene().tryGet<Mesh>(part)) mesh->seenBy = SeenBy::AllButEye;
    }
    input().setCursorMode(Vkm::Platform::CursorMode::Disabled);
    m_viewTaken = true;
}

} // namespace Paintball

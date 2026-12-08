#include "walker.h"

#include <cmath>

#include "base/math/axes.h"
#include "base/math/damp.h"
#include "base/math/rotation.h"
#include "core/frame/water/water_data.h"
#include "ecs/component/animation/animation_end.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/stance.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/resource_manager.h"

#include "flame.h"
#include "lamp.h"

using namespace Vkm::Engine;

namespace Town {

namespace {

constexpr float DEEP = 1.8f;  ///< How far under the sea's surface the feet may go, in meters, before the player is put back where it started.

} // namespace

void Walker::onStart() {
    m_start = get<Transform>();
    m_rig   = findPartWith<Animator>();
    // The arm that carries the pole, from the pole's socket up the rig, and over each turn the one that lifts it.
    Animator* animator = tryGet<Animator>(m_rig);
    const BoneSocket* socket = tryGet<BoneSocket>(findPartWith<BoneSocket>());
    const SkeletonAsset* rig = animator ? resources().tryGet(animator->skeleton) : nullptr;
    const int32_t hand    = socket && rig ? rig->indexOf(socket->bone) : -1;
    const int32_t forearm = hand < 0 ? -1 : rig->bones[hand].parent;
    const int32_t upper   = forearm < 0 ? -1 : rig->bones[forearm].parent;
    if (upper < 0) return;
    animator->adjust = {
        BoneAdjust::aimed(*rig, upper, forearm, carryUpperArm),
        BoneAdjust::aimed(*rig, upper, forearm, liftedArm),
        BoneAdjust::aimed(*rig, forearm, hand, carryForearm),
        BoneAdjust::aimed(*rig, forearm, hand, liftedArm),
    };
    liftArm(0.0f);
}

void Walker::onFixedUpdate(float dt) {
    CharacterController* controller = tryGet<CharacterController>();
    if (!controller) return;

    // Waded too deep into the sea, it is put back where it started.
    const glm::vec3   feet = worldPosition();
    const WaterSample sea  = waterAt(feet);
    if (sea.wet && sea.surface - feet.y > DEEP) {
        teleport(m_start);
        return;
    }

    // In the air it loops jumpClip until it lands. A step up or down is walked.
    if (controller->airborne) playAnimation(jumpClip);
    else if (m_lifting <= 0.0f) playBySpeed(controller->measuredSpeed);

    glm::vec3 facing(0.0f);
    if (m_lifting > 0.0f) {
        // It stands facing the lamp while the pole goes up and down, and lights it at the top.
        const float half = liftTime * 0.5f;
        const bool  top  = m_lifting > half && m_lifting - dt <= half;
        m_lifting -= dt;
        controller->moveInput = glm::vec3(0.0f);
        facing                = worldPosition(m_lamp) - worldPosition();
        facing.y              = 0.0f;
        if (top) {
            const Flame* flame = findBehavior<Flame>();
            Lamp* lamp = flame && flame->left() > 0.0f ? findBehavior<Lamp>(m_lamp) : nullptr;
            if (lamp) lamp->light();
            playBySpeed(0.0f, Stance::Standing, half);
        }
        liftArm(m_lifting > 0.0f ? std::sin(glm::pi<float>() * m_lifting / liftTime) : 0.0f);
    } else {
        // It jogs where the view looks, or sprints, and lifts the pole to the lamp in reach while the flame burns.
        facing                = alongView(axis("Move/Right"), axis("Move/Forward"));
        m_sprinting           = Math::hasDirection(facing) && held("Run");
        controller->moveInput = facing * (m_sprinting ? sprintSpeed : jogSpeed);
        if (pressed("Jump")) controller->jumpRequested = true;
        const Flame* flame = findBehavior<Flame>();
        if (Lamp* lamp = pressed("Use") && flame && flame->left() > 0.0f ? lampInReach() : nullptr) {
            m_lamp      = lamp->entity();
            m_lifting   = liftTime;
            m_sprinting = false;
            playAnimation(reachClip, liftTime * 0.5f, AnimationEnd::Hold);
        }
    }
    // Turns the entity, forward -Z, toward where it goes.
    if (Math::hasDirection(facing)) {
        Transform& body = get<Transform>();
        body.rotation = glm::slerp(body.rotation, Math::lookRotation(facing), Math::damp(turnSpeed, dt));
    }
}

Lamp* Walker::lampInReach() {
    const CharacterController* controller = tryGet<CharacterController>();
    if (!controller || !controller->grounded) return nullptr;

    Lamp* nearest = nullptr;
    float best    = reach;
    forEachBehavior<Lamp>([&](EntityId id, Lamp& lamp) {
        const float away = glm::length(worldPosition(id) - worldPosition());
        if (lamp.lit() || away > best) return;
        nearest = &lamp;
        best    = away;
    });
    return nearest;
}

bool Walker::inReach(EntityId lamp) const {
    return glm::length(worldPosition(lamp) - worldPosition()) <= reach;
}

void Walker::liftArm(float lifted) {
    Animator* animator = tryGet<Animator>(m_rig);
    if (!animator) return;
    for (size_t i = 1; i < animator->adjust.size(); i += 2) animator->adjust[i].weight = lifted;
}

} // namespace Town

#pragma once

#include <vector>

#include "core/system.h"
#include "debug/error/fault_latch.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

struct CharacterController;
struct Rigidbody;

/**
 * @brief Steers every CharacterController's body as its moveInput asks, and works out what the character stands on. It sets the body's velocity and never its position (docs/physics/using.md, "The character controller"). It comes after PhysicsSystem, whose contacts of this tick it reads.
 */
class CharacterControllerSystem : public System {
    public:
        CharacterControllerSystem() = default;
        ~CharacterControllerSystem() override = default;

        CharacterControllerSystem(const CharacterControllerSystem& other) = delete;
        CharacterControllerSystem& operator=(const CharacterControllerSystem& other) = delete;

        CharacterControllerSystem(CharacterControllerSystem && other) = delete;
        CharacterControllerSystem& operator=(CharacterControllerSystem && other) = delete;

    public:
        void fixedUpdate(FrameContext& ctx) override;

        /**
         * @brief Whether a replay runs this system again.
         *
         * @return Always true.
         */
        bool isReplayed() const override { return true; }

    private:
        /**
         * @brief Steer one character for this tick. One that this end does not simulate stays as the server left it.
         *
         * @param ctx Gives the scene, the network session and the tick.
         * @param id  The character.
         * @param cc  What gameplay asks for is read from it, and how the character stands is written to it.
         * @param rb  Its velocity is set.
         */
        void steer(FrameContext& ctx, EntityId id, CharacterController& cc, Rigidbody& rb);

        /// Log a character without a capsule, or with a body that contacts can topple.
        void warnOfBody(bool capsule, const Rigidbody& rb);

    private:
        FaultLatch            m_noCapsule;  ///< No enabled capsule Collider.
        FaultLatch            m_spinnable;  ///< The Rigidbody has freezeRotation off.
        std::vector<EntityId> m_order;      ///< This tick's characters by entity slot.
};

} // namespace Vkm::Engine

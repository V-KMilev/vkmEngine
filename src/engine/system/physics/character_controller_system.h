#pragma once

#include <cstdint>
#include <vector>

#include "core/system.h"
#include "debug/error/fault_latch.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

struct CharacterController;
struct Rigidbody;

/**
 * @brief Steers every CharacterController's body as its moveInput asks, works out what the character stands on, and says when one lands (LandingEvent).
 *
 * It sets the body's velocity and never its position (docs/physics/using.md, "The character controller"). It comes after PhysicsSystem, whose contacts of this tick it reads.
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
         * @brief Steer one character for this tick.
         *
         * One that this end does not simulate stays as the server left it.
         *
         * @param ctx Gives the scene, the network session and the tick.
         * @param id  The character.
         * @param cc  What gameplay asks for is read from it, and how the character stands is written to it.
         * @param rb  Its velocity is set.
         */
        void steer(FrameContext& ctx, EntityId id, CharacterController& cc, Rigidbody& rb);

        /**
         * @brief Queue a LandingEvent for each character that has come down since the last live tick, and note those now in the air.
         *
         * @param ctx Gives the scene and the event bus.
         */
        void reportLandings(FrameContext& ctx);

    private:
        /// A character that was airborne at the end of the last live tick.
        struct Fall {
            EntityId entity;
            uint8_t  teleports = 0;     ///< Its Rigidbody::teleports then. One put on the ground since has not landed.
            float    speed     = 0.0f;  ///< Downward, in m/s.
        };

    private:
        FaultLatch            m_noCapsule;  ///< No enabled capsule Collider.
        std::vector<EntityId> m_order;      ///< This tick's characters by entity slot.
        std::vector<Fall>     m_falls;
        uint64_t              m_world = 0;  ///< The Scene::epoch that m_falls is of.
};

} // namespace Vkm::Engine

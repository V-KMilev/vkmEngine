#pragma once

#include "base/event/event_bus.h"
#include "core/system.h"

namespace Vkm::Engine {

/**
 * @brief Plays the ground under every character with Footsteps, at the AnimationEvents of its rig's footstep markers and at its LandingEvents.
 *
 * It walks no entities: it only listens. See docs/audio/using.md, "Footsteps".
 */
class FootstepSystem : public System {
    public:
        FootstepSystem() = default;
        ~FootstepSystem() override = default;

        FootstepSystem(const FootstepSystem& other) = delete;
        FootstepSystem& operator=(const FootstepSystem& other) = delete;

        FootstepSystem(FootstepSystem && other) = delete;
        FootstepSystem& operator=(FootstepSystem && other) = delete;

    public:
        void init(FrameContext& ctx) override;
        void shutdown(FrameContext& ctx) override;

    private:
        ListenerId m_stepListener = 0;
        ListenerId m_landListener = 0;
};

} // namespace Vkm::Engine

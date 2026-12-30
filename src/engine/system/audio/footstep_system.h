#pragma once

#include <cstddef>
#include <future>
#include <vector>

#include <glm/glm.hpp>

#include "base/event/event_bus.h"
#include "core/system.h"
#include "ecs/entity.h"
#include "resource/asset/audio_clip_asset.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;

/**
 * @brief Plays the ground under every character with Footsteps, at the AnimationEvents of its rig's footstep markers and at its LandingEvents.
 *
 * Where snow covers the ground, one of the engine's recordings is heard in place of its own sound.
 *
 * It walks no entities, as each step and landing comes to it as an event. See docs/audio/using.md, "Footsteps".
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
        void update(FrameContext& ctx) override;
        void shutdown(FrameContext& ctx) override;

    private:
        /**
         * @brief The sound of a step at a place: the next of EngineSounds::STEPS_SNOW in snow, or else the ground's own.
         *
         * A scene that mutes its weather (AcousticsSettings::weather) hears the ground's own alone.
         *
         * @param character Whose step it is. It keeps no snow off its own feet.
         * @param at        In world space.
         * @param ground    The ground's own sound.
         */
        AudioClipHandle underfoot(
            Scene& scene,
            ResourceManager& resources,
            EntityId character,
            const glm::vec3& at,
            AudioClipHandle ground
        );

    private:
        ListenerId m_stepListener = 0;
        ListenerId m_landListener = 0;

        std::shared_future<std::vector<AudioClipAsset>> m_snow;       ///< EngineSounds::STEPS_SNOW, read on a worker once snow first lies.
        size_t                                          m_steps = 0;  ///< How many steps in snow have been heard.
};

} // namespace Vkm::Engine

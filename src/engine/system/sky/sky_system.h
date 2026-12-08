#pragma once

#include "core/system.h"

namespace Vkm::Engine {

/**
 * @brief Makes the scene's key light (findKeyLight) shine from the Environment's sun by day, and from its moon at night.
 *
 * While `sky.procedural` is on, it writes the light's rotation, color and intensity in every frame, so set the Environment and not the Light.
 */
class SkySystem : public System {
    public:
        SkySystem() = default;
        ~SkySystem() override = default;

        SkySystem(const SkySystem& other) = delete;
        SkySystem& operator=(const SkySystem& other) = delete;

        SkySystem(SkySystem && other) = delete;
        SkySystem& operator=(SkySystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;
};

} // namespace Vkm::Engine

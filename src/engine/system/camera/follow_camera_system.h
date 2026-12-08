#pragma once

#include "core/system.h"

namespace Vkm::Engine {

/**
 * @brief Places every camera that has a FollowCamera behind its target, in each frame in which the simulation moves. See docs/render/using.md, "Cameras".
 */
class FollowCameraSystem : public System {
    public:
        static constexpr float RETURN_RATE = 3.0f;  ///< How fast a camera that a wall pulled in moves back out, per second (Math::damp).

        FollowCameraSystem() = default;
        ~FollowCameraSystem() override = default;

        FollowCameraSystem(const FollowCameraSystem& other) = delete;
        FollowCameraSystem& operator=(const FollowCameraSystem& other) = delete;

        FollowCameraSystem(FollowCameraSystem && other) = delete;
        FollowCameraSystem& operator=(FollowCameraSystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;
};

} // namespace Vkm::Engine

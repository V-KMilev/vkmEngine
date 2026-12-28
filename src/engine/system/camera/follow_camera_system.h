#pragma once

#include "core/system.h"

namespace Vkm::Engine {

/**
 * @brief Places every camera that has a FollowCamera behind its target, in each frame in which the simulation moves.
 *
 * See docs/render/using.md, "Cameras".
 */
class FollowCameraSystem : public System {
    public:
        static constexpr float HOLD_TIME   = 0.25f;  ///< How long something may stand between a camera and its target, while the camera's own way is clear, before it pulls in.
        static constexpr float RETURN_RATE = 5.0f;   ///< How fast a camera that a wall pulled in moves back out, per second: the rate of a critically damped spring.
        static constexpr float SHOWN_AGAIN = 1.25f;  ///< How much farther out than it hid it a camera shows the character that filled its view (FollowCamera::tooNear).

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

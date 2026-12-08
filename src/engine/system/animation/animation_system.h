#pragma once

#include "core/system.h"

namespace Vkm::Engine {

struct Animation;
struct Transform;

/**
 * @brief Plays every Animation component: it writes the pose into the entity's local Transform.
 */
class AnimationSystem : public System {
    public:
        AnimationSystem() = default;
        ~AnimationSystem() override = default;

        AnimationSystem(const AnimationSystem& other) = delete;
        AnimationSystem& operator=(const AnimationSystem& other) = delete;

        AnimationSystem(AnimationSystem && other) = delete;
        AnimationSystem& operator=(AnimationSystem && other) = delete;

    public:
        void fixedUpdate(FrameContext& ctx) override;

        /**
         * @brief Write into @p transform the pose that @p animation has at @p time.
         *
         * @param animation A track without keyframes leaves its part of @p transform as it is.
         * @param time      Seconds from the start.
         * @param transform The Transform to write.
         */
        static void poseAt(const Animation& animation, float time, Transform& transform);

};

} // namespace Vkm::Engine

#pragma once

#include <cstdint>
#include <vector>

#include "core/system.h"

namespace Vkm::Engine {

class NetSession;
class Scene;
struct Animation;
struct DrawnPose;
struct Transform;

/**
 * @brief Plays every Animation on what this end simulates (NetSession::simulates): it writes the pose into the entity's local Transform.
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

        /**
         * @brief Gather where every playing Animation has its entity in a frame that falls between two ticks.
         *
         * Only on what this end simulates. What something else has moved since the tick stays there. A loop that jumps back stays at its end until the tick, which is when what it carries jumps too.
         *
         * @param scene The scene, as the last tick left it.
         * @param net   Says what this end simulates.
         * @param ahead Seconds since that tick, at most one tick. With 0 there are none.
         * @param poses Receives them, in place of what it held.
         */
        static void gatherDrawnPoses(
            const Scene& scene,
            const NetSession& net,
            float ahead,
            std::vector<DrawnPose>& poses
        );

    private:
        std::vector<uint8_t> m_jumped;  ///< For each Animation, in the storage's order: whether this tick put its entity elsewhere without moving it there.
};

} // namespace Vkm::Engine

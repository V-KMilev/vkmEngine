#pragma once

#include <cstdint>

#include "core/frame_context.h"

namespace Vkm::Engine {

/**
 * @brief The stages of a frame.
 *
 * They run in this order, in update() and fixedUpdate() alike; within one, systems run in registration order.
 */
enum class SystemStage : uint8_t {
    Input        = 0,
    Simulation   = 1,
    Transform    = 2,
    Visibility   = 3,
    Render       = 4,
    Editor       = 5,

    Count  ///< The number of stages.
};

/**
 * @brief The base of every per-frame system: each hook does nothing until a system overrides it.
 */
class System {
    public:
        virtual ~System() = default;

        System(const System& other) = delete;
        System& operator=(const System& other) = delete;

        System(System && other) = delete;
        System& operator=(System && other) = delete;

    public:
        /**
         * @brief Whether this system may be re-run over a tick that already happened, as a client does when its prediction disagrees with the server.
         *
         * A replayed system must be a pure function of world and command. One with effects (events, sounds) answers false, or true and leaves them to what it runs, as BehaviorSystem does (isReplaying()).
         *
         * @return True to take part in the replay pass.
         */
        virtual bool isReplayed() const { return false; }

        /**
         * @brief Called once before the first frame.
         *
         * @param ctx No frame has run, so its products are all null.
         */
        virtual void init(FrameContext& ctx) {}

        /**
         * @brief Called once as the session ends, in reverse registration order, while every service still stands.
         *
         * @param ctx As init() was handed it.
         */
        virtual void shutdown(FrameContext& ctx) {}

        /**
         * @brief Run this system for the current frame.
         *
         * @param ctx This frame's services and the products published so far.
         */
        virtual void update(FrameContext& ctx) {}

        /**
         * @brief Run this system at the fixed rate, 0 or more times a frame; the step is ctx.clock.fixedStep().
         *
         * It runs before any producer stage, so ctx.visibility and ctx.ui are null. ctx.poses holds this tick's poses after SkeletalAnimationSystem's fixedUpdate.
         *
         * @param ctx This frame's services; see above for which products are set.
         */
        virtual void fixedUpdate(FrameContext& ctx) {}

    protected:
        System() = default;
};

} // namespace Vkm::Engine

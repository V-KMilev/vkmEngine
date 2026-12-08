#pragma once

#include <vector>

#include "ecs/entity.h"

namespace Vkm::Engine {

struct FrameContext;

/**
 * @brief An entity that destroyAfter() will destroy, with the seconds left.
 */
struct TimedDestroy {
    EntityId entity;
    float    seconds = 0.0f;
};

/**
 * @brief What every behavior can reach: the session's frame, and what BehaviorSystem has to do for it after the hooks.
 */
struct BehaviorContext {
    FrameContext*             frame   = nullptr;
    std::vector<EntityId>     pendingDestroy;     ///< From destroy(). Emptied after each pass.
    std::vector<TimedDestroy> timedDestroy;       ///< From destroyAfter(). Counted down on live ticks.
    bool                      ticking = false;    ///< True while BehaviorSystem runs a fixed tick.
};

} // namespace Vkm::Engine

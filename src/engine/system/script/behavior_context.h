#pragma once

#include <utility>
#include <vector>

#include "ecs/entity.h"

namespace Vkm::Engine {

class BehaviorBase;
struct FrameContext;

/// Behaviors with their entities, as forEachBehavior() goes through them.
using NamedBehaviors = std::vector<std::pair<EntityId, BehaviorBase*>>;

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

    NamedBehaviors            named;              ///< What each forEachBehavior() call goes through, after the calls it is inside. Kept, so a call allocates nothing, and cleared as a frame begins (BehaviorSystem::gather).
};

} // namespace Vkm::Engine

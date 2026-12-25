#include "system/script/behavior_system.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

#include "core/clock.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "base/event/event_bus.h"
#include "core/frame/arrival/scene_change.h"
#include "net/net_session.h"
#include "system/script/behavior_base.h"
#include "system/script/behaviors.h"

namespace Vkm::Engine {

namespace {

// after() counts in ticks, so a frame's passes leave its calls waiting.
constexpr bool FRAME_RUNS_DUE = false;

// A hook may move or free the list, so the component is looked up again before each behavior.
template<typename Fn>
void forEachBehaviorOf(Scene& scene, EntityId entity, Fn&& fn) {
    const ScriptComponent* first = scene.tryGet<ScriptComponent>(entity);
    if (!first) return;

    const size_t behaviorCount = first->behaviors.size();
    for (size_t i = 0; i < behaviorCount; ++i) {
        ScriptComponent* sc = scene.tryGet<ScriptComponent>(entity);
        if (!sc || i >= sc->behaviors.size()) break;

        if (BehaviorBase* behavior = sc->behaviors[i].get()) fn(*behavior);
    }
}

template<typename Arg>
struct ContactHook {
    const char* name;
    void (BehaviorBase::*call)(Arg);
};

ContactHook<const Collision&> collisionHook(ContactPhase phase) {
    switch (phase) {
        case ContactPhase::Began:  return {"onCollisionEnter", &BehaviorBase::onCollisionEnter};
        case ContactPhase::Stayed: return {"onCollisionStay",  &BehaviorBase::onCollisionStay};
        case ContactPhase::Ended:  break;
    }
    return {"onCollisionExit", &BehaviorBase::onCollisionExit};
}

ContactHook<EntityId> triggerHook(ContactPhase phase) {
    switch (phase) {
        case ContactPhase::Began:  return {"onTriggerEnter", &BehaviorBase::onTriggerEnter};
        case ContactPhase::Stayed: return {"onTriggerStay",  &BehaviorBase::onTriggerStay};
        case ContactPhase::Ended:  break;
    }
    return {"onTriggerExit", &BehaviorBase::onTriggerExit};
}

} // namespace

template<typename Fn>
void BehaviorSystem::guard(BehaviorBase& behavior, const char* hookName, Fn&& fn) {
    if (behavior.runGuarded(hookName, std::forward<Fn>(fn))) {
        behavior.m_disabled = true;
    }
}

void BehaviorSystem::gather(FrameContext& ctx) {
    Scene& scene = ctx.scene;
    m_tickList.clear();
    // What a forEachBehavior() that threw left over.
    m_context.named.clear();
    auto* storage = scene.storage<ScriptComponent>();
    if (!storage) return;

    // A behavior that is not simulated here still draws and plays sounds in a live tick.
    const bool replaying = ctx.net.isReplaying();
    m_tickList.reserve(storage->size());
    storage->forEach([&](uint32_t entityIdx, ScriptComponent&) {
        const EntityId entity = scene.liveAt(entityIdx);
        if (replaying && !ctx.net.simulates(scene, entity)) return;
        m_tickList.push_back(entity);
    });

    // Hooks change each other's state, so the order must depend on the world alone.
    std::sort(
        m_tickList.begin(),
        m_tickList.end(),
        [](EntityId a, EntityId b) { return a.slot() < b.slot(); }
    );
}

void BehaviorSystem::startNew(Scene& scene) {
    // All are bound first, then all are started, and only then do other hooks run. So an onStart can call another behavior, which may not have started yet.
    for (const EntityId id : m_tickList) {
        forEachBehaviorOf(scene, id, [&](BehaviorBase& behavior) {
            if (!behavior.m_disabled && !behavior.m_started) behavior.bindContext(id, m_context);
        });
    }
    for (const EntityId id : m_tickList) {
        forEachBehaviorOf(scene, id, [&](BehaviorBase& behavior) {
            if (behavior.m_disabled || behavior.m_started) return;
            // An earlier onStart may have added this behavior after the first loop.
            behavior.bindContext(id, m_context);
            guard(behavior, "onStart", [&] {
                behavior.onStart();
                behavior.m_started = true;
            });
        });
    }
}

void BehaviorSystem::runHook(
    Scene& scene,
    float dt,
    const char* hookName,
    void (BehaviorBase::*hook)(float),
    bool runsDue
) {
    for (const EntityId id : m_tickList) {
        forEachBehaviorOf(scene, id, [&](BehaviorBase& behavior) {
            if (behavior.m_disabled || !behavior.m_started) return;
            guard(behavior, hookName, [&] { (behavior.*hook)(dt); });
            if (runsDue && !behavior.m_after.empty()) runDue(behavior, dt);
        });
    }
}

template<typename Arg>
void BehaviorSystem::dispatchEntityHook(
    Scene& scene,
    EntityId target,
    const std::remove_reference_t<Arg>& arg,
    const char* hookName,
    void (BehaviorBase::*hook)(Arg)
) {
    forEachBehaviorOf(scene, target, [&](BehaviorBase& behavior) {
        if (!behavior.m_started || behavior.m_disabled) return;
        guard(behavior, hookName, [&] { (behavior.*hook)(arg); });
    });
}

void BehaviorSystem::dispatchContacts(Scene& scene) {
    m_dispatchCollisions.clear();
    m_dispatchCollisions.swap(m_collisions);
    for (const CollisionEvent& e : m_dispatchCollisions) {
        const auto hook = collisionHook(e.phase);
        dispatchEntityHook(scene, e.a, Collision::seenBy(e, e.a), hook.name, hook.call);
        dispatchEntityHook(scene, e.b, Collision::seenBy(e, e.b), hook.name, hook.call);
    }
    m_dispatchTriggers.clear();
    m_dispatchTriggers.swap(m_triggers);
    for (const TriggerEvent& e : m_dispatchTriggers) {
        const auto hook = triggerHook(e.phase);
        dispatchEntityHook(scene, e.trigger, e.other, hook.name, hook.call);
    }
}

void BehaviorSystem::fireDestroy(BehaviorBase& behavior) {
    if (behavior.m_started) {
        behavior.runGuarded("onDestroy", [&] { behavior.onDestroy(); });
    }
    behavior.clearSubscriptions();
}

void BehaviorSystem::runDue(BehaviorBase& behavior, float step) {
    // Such a call may add another one, which waits for the next tick, or end its behavior, which empties the list.
    std::vector<BehaviorBase::Delayed>& waiting = behavior.m_after;
    const size_t asked = waiting.size();
    for (size_t i = 0; i < asked && i < waiting.size(); ++i) {
        waiting[i].seconds -= step;
        if (waiting[i].seconds > 0.0f) continue;
        // Taken out first, because the call may make the list grow and move.
        std::function<void()> due;
        due.swap(waiting[i].fn);
        guard(behavior, "after", due);
    }
    const auto spent = [](const BehaviorBase::Delayed& delayed) { return !delayed.fn; };
    waiting.erase(std::remove_if(waiting.begin(), waiting.end(), spent), waiting.end());
}

void BehaviorSystem::countDownTimedDestroy(float step) {
    if (m_context.timedDestroy.empty()) return;
    const auto due = [&](TimedDestroy& timed) {
        timed.seconds -= step;
        if (timed.seconds > 0.0f) return false;
        m_context.pendingDestroy.push_back(timed.entity);
        return true;
    };
    const auto kept = std::remove_if(m_context.timedDestroy.begin(), m_context.timedDestroy.end(), due);
    m_context.timedDestroy.erase(kept, m_context.timedDestroy.end());
}

void BehaviorSystem::drainPendingDestroy(Scene& scene) {
    if (m_context.pendingDestroy.empty()) return;
    // Swapped out, so that a destroy asked for in an onDestroy waits for the next pass.
    m_destroying.clear();
    m_destroying.swap(m_context.pendingDestroy);
    for (EntityId entity : m_destroying) {
        if (scene.isAlive(entity)) scene.destroyEntity(entity);
    }
}

void BehaviorSystem::init(FrameContext& ctx) {
    m_context.frame = &ctx;

    ctx.scene.addObserver(this);

    // Only collected here. The next tick calls the hooks.
    m_collisionListener = ctx.events.subscribe<CollisionEvent>(
        [this](const CollisionEvent& e) { m_collisions.push_back(e); }
    );
    m_triggerListener = ctx.events.subscribe<TriggerEvent>(
        [this](const TriggerEvent& e) { m_triggers.push_back(e); }
    );
    // Sent while the old world still exists.
    m_endingListener = ctx.events.subscribe<WorldEnding>(
        [this](const WorldEnding&) { endWorld(m_context.frame->scene); }
    );
}

void BehaviorSystem::onEntityDestroyed(EntityId entity) {
    if (!m_context.frame) return;
    Scene& scene = m_context.frame->scene;
    forEachBehaviorOf(scene, entity, [](BehaviorBase& behavior) { fireDestroy(behavior); });

    // A hook of one of them may be running, as when an entity destroys itself.
    ScriptComponent* script = scene.tryGet<ScriptComponent>(entity);
    if (!script) return;
    for (std::unique_ptr<BehaviorBase>& behavior : script->behaviors) m_ended.push_back(std::move(behavior));
    script->behaviors.clear();
}

void BehaviorSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("BehaviorSystem");

    Scene& scene = ctx.scene;

    const bool flows = ctx.clock.simDelta() > 0.0f;
    if (flows) {
        gather(ctx);
        startNew(scene);
        runHook(scene, ctx.clock.simDelta(), "onUpdate", &BehaviorBase::onUpdate, FRAME_RUNS_DUE);
    }

    // While the game or a menu pauses time, new behaviors are started here, so that a menu can answer its buttons (docs/script/using.md, "Time and pause").
    const float realDelta = ctx.clock.deltaTime();
    const bool  standing  = !flows && ctx.clock.isWorldPlayed();
    if (realDelta > 0.0f) {
        gather(ctx);
        if (standing) startNew(scene);
        runHook(scene, realDelta, "onRealtimeUpdate", &BehaviorBase::onRealtimeUpdate, FRAME_RUNS_DUE);
    }

    drainPendingDestroy(scene);
    m_ended.clear();
}

void BehaviorSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("BehaviorSystem::fixed");

    Scene& scene     = ctx.scene;
    const float step = ctx.clock.fixedStep();
    // A replay runs again a tick that ran live, which started what was new and heard the contacts.
    const bool live = !ctx.net.isReplaying();

    gather(ctx);
    if (live) {
        startNew(scene);
        // After the start, so that a behavior made in the last tick hears its first touch.
        dispatchContacts(scene);
    }
    m_context.ticking = true;
    runHook(scene, step, "onFixedUpdate", &BehaviorBase::onFixedUpdate, live);
    m_context.ticking = false;

    if (live) countDownTimedDestroy(step);

    drainPendingDestroy(scene);
    m_ended.clear();
}

void BehaviorSystem::shutdown(FrameContext& ctx) {
    ctx.events.unsubscribe<CollisionEvent>(m_collisionListener);
    ctx.events.unsubscribe<TriggerEvent>(m_triggerListener);
    ctx.events.unsubscribe<WorldEnding>(m_endingListener);
    m_collisionListener = 0;
    m_triggerListener   = 0;
    m_endingListener    = 0;

    // While the bus still exists, for the subscriptions and onDestroy.
    endSession(ctx.scene);
    ctx.scene.removeObserver(this);
}

void BehaviorSystem::endWorld(Scene& scene) {
    // An onDestroy may change the storage.
    std::vector<EntityId> scripted;
    if (auto* storage = scene.storage<ScriptComponent>()) {
        scripted.reserve(storage->size());
        storage->forEach([&](uint32_t entityIdx, ScriptComponent&) {
            scripted.push_back(scene.liveAt(entityIdx));
        });
    }

    for (const EntityId id : scripted) {
        forEachBehaviorOf(scene, id, [&](BehaviorBase& behavior) {
            fireDestroy(behavior);
            behavior.m_started  = false;
            behavior.m_disabled = false;
        });
    }
    // Last, so that a destroy asked for in an onDestroy is dropped too.
    m_context.pendingDestroy.clear();
    m_context.timedDestroy.clear();
    m_collisions.clear();
    m_triggers.clear();
    // While the module that they come from is loaded.
    m_ended.clear();
}

void BehaviorSystem::endSession(Scene& scene) {
    endWorld(scene);
    if (m_context.frame) m_context.frame->carried.clear();
}

} // namespace Vkm::Engine

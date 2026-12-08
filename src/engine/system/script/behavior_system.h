#pragma once

#include <memory>
#include <type_traits>
#include <vector>

#include "core/system.h"
#include "ecs/entity.h"
#include "ecs/scene.h"
#include "system/physics/physics_events.h"
#include "system/script/behavior_base.h"

namespace Vkm::Engine {

class Scene;
class ResourceManager;
class EventBus;

/**
 * @brief Runs the behaviors in every ScriptComponent, from onStart to onDestroy.
 *
 * See docs/script/inside.md, "BehaviorSystem".
 */
class BehaviorSystem : public System, public ISceneObserver {
    public:
        BehaviorSystem() = default;
        ~BehaviorSystem() override = default;

        BehaviorSystem(const BehaviorSystem& other) = delete;
        BehaviorSystem& operator=(const BehaviorSystem& other) = delete;

        BehaviorSystem(BehaviorSystem && other) = delete;
        BehaviorSystem& operator=(BehaviorSystem && other) = delete;

    public:
        void init(FrameContext& ctx) override;
        void update(FrameContext& ctx) override;
        void fixedUpdate(FrameContext& ctx) override;

        /**
         * @brief Whether a replay runs this system again.
         *
         * @return Always true.
         */
        bool isReplayed() const override { return true; }

        void shutdown(FrameContext& ctx) override;

        /**
         * @brief Call onDestroy on the behaviors of @p entity before its ScriptComponent is removed, and keep them until the pass ends.
         *
         * @param entity The entity being destroyed.
         */
        void onEntityDestroyed(EntityId entity) override;

        /**
         * @brief End the world's behaviors: call onDestroy on every behavior that has started, and make all of them ready to start again.
         *
         * It also removes their subscriptions and drops every destroy that still waits. What the game carries stays (BehaviorBase::carried). Call it while the module is loaded and the event bus exists.
         *
         * @param scene The world that ends.
         */
        void endWorld(Scene& scene);

        /**
         * @brief End the session: endWorld(), then drop what the game carries, whose types are the module's.
         *
         * @param scene The world that ends with the session.
         */
        void endSession(Scene& scene);

    private:
        /**
         * @brief List the entities whose behaviors this pass runs, in slot order.
         *
         * A replay lists only what this end simulates.
         *
         * @param ctx Gives the scene and the session.
         */
        void gather(FrameContext& ctx);

        /**
         * @brief Start the listed behaviors that have not started.
         *
         * Not in a replay, where what an onStart asks for once is dropped as a repeat.
         *
         * @param scene Holds the listed entities.
         */
        void startNew(Scene& scene);

        /**
         * @brief Call @p hook on every listed behavior that has started and is enabled.
         *
         * @param scene    Holds the listed entities.
         * @param dt       The time to pass to the hook.
         * @param hookName For error reports.
         * @param hook     The hook to call.
         * @param runsDue  Whether each behavior's after() calls are counted down after its hook, as in a live tick.
         */
        void runHook(
            Scene& scene,
            float dt,
            const char* hookName,
            void (BehaviorBase::*hook)(float),
            bool runsDue
        );

        /**
         * @brief Call the contact hooks for what the physics reported in the last live tick.
         *
         * @param scene Holds the entities that touched.
         */
        void dispatchContacts(Scene& scene);

        /**
         * @brief Call a contact hook on every enabled behavior of @p target.
         *
         * @tparam Arg     What the hook takes: a Collision or the other entity.
         * @param scene    Holds the target.
         * @param target   The entity whose behaviors get the contact.
         * @param arg      The contact, as @p target sees it.
         * @param hookName For error reports.
         * @param hook     The hook to call.
         */
        template<typename Arg>
        void dispatchEntityHook(
            Scene& scene,
            EntityId target,
            const std::remove_reference_t<Arg>& arg,
            const char* hookName,
            void (BehaviorBase::*hook)(Arg)
        );

        /**
         * @brief Count down the after() calls of @p behavior by @p step, and make those that are due.
         *
         * @param behavior Has the waiting calls.
         * @param step     The length of the tick, in seconds.
         */
        void runDue(BehaviorBase& behavior, float step);

        /**
         * @brief Count down the destroyAfter() entries by @p step, and queue the entities that are due.
         *
         * @param step The length of the tick, in seconds.
         */
        void countDownTimedDestroy(float step);

        /**
         * @brief Destroy the queued entities, after the hooks, so that no component disappears during the loop over them.
         *
         * @param scene Holds the entities.
         */
        void drainPendingDestroy(Scene& scene);

        /**
         * @brief Run a hook.
         *
         * If it throws, report the error and disable the behavior.
         *
         * @tparam Fn       The type of @p fn.
         * @param  behavior The behavior that the hook belongs to.
         * @param  hookName For error reports.
         * @param  fn       Calls the hook.
         */
        template<typename Fn>
        static void guard(BehaviorBase& behavior, const char* hookName, Fn&& fn);

        /**
         * @brief Call onDestroy on @p behavior if it has started, then remove its subscriptions.
         *
         * An exception is reported.
         *
         * @param behavior The behavior that ends.
         */
        static void fireDestroy(BehaviorBase& behavior);

    private:
        std::vector<CollisionEvent> m_collisions;
        std::vector<TriggerEvent>   m_triggers;

        std::vector<CollisionEvent> m_dispatchCollisions;  ///< The contacts being handled, taken out of the lists above because a hook may add new ones.
        std::vector<TriggerEvent>   m_dispatchTriggers;

        ListenerId m_collisionListener = 0;  ///< Kept so that shutdown() can remove the listeners, which capture `this`.
        ListenerId m_triggerListener   = 0;
        ListenerId m_endingListener    = 0;

        std::vector<EntityId> m_tickList;  ///< Collected before any hook runs, because a hook that adds a ScriptComponent may move the storage.

        std::vector<EntityId> m_destroying;  ///< The entities that drainPendingDestroy() is destroying.

        std::vector<std::unique_ptr<BehaviorBase>> m_ended;  ///< The behaviors of destroyed entities, freed when the pass ends, as an entity may be destroyed from a hook of its own.

        BehaviorContext m_context;
};

} // namespace Vkm::Engine

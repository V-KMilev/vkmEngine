#pragma once

#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "vkm_log/logger.h"

#include "base/event/event_bus.h"
#include "core/graphics.h"
#include "core/sound.h"
#include "base/math/ray.h"
#include "base/reflect/reflect.h"
#include "core/frame_context.h"
#include "debug/draw/debug_draw.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/animation/animator.h"
#include "ecs/entity.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/prefab_ref.h"
#include "net/net_session.h"
#include "core/input_map.h"
#include "vkm_platform/window/window.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset_ref.h"
#include "system/physics/physics_events.h"
#include "system/physics/query.h"
#include "system/script/behavior_context.h"
#include "system/script/game_handles.h"
#include "core/frame/scene_change.h"
#include "core/frame/screen_view.h"
#include "core/frame/ui_events.h"

namespace Vkm::Engine {

class BehaviorBase;
class BehaviorFieldVisitor;
class ResourceManager;
struct AnimationClipAsset;
struct AudioClipAsset;
struct Transform;
struct WaterSample;

template<typename T>
T& addBehavior(Scene& scene, EntityId entity);

namespace Detail {

/**
 * @brief The event type that a listener takes, found from the parameter of its call operator.
 *
 * @tparam Fn A lambda that is not generic, a function object or a function pointer.
 */
template<typename Fn>
struct ListenerEvent {
    using type = typename ListenerEvent<decltype(&Fn::operator())>::type;
};

template<typename C, typename R, typename A>
struct ListenerEvent<R (C::*)(A) const> {
    using type = std::decay_t<A>;
};

template<typename C, typename R, typename A>
struct ListenerEvent<R (C::*)(A)> {
    using type = std::decay_t<A>;
};

template<typename R, typename A>
struct ListenerEvent<R (*)(A)> {
    using type = std::decay_t<A>;
};

/**
 * @brief The first behavior on @p entity whose typeName() is @p typeName.
 *
 * @param scene    Holds the entity.
 * @param entity   One that is dead or has no ScriptComponent has no behaviors.
 * @param typeName The registered name of the behavior.
 * @return The behavior, or null.
 */
BehaviorBase* findBehaviorNamed(Scene& scene, EntityId entity, std::string_view typeName);

/**
 * @brief The entity that has a behavior named @p typeName. Of several, the lowest slot.
 *
 * @param scene    The scene to search.
 * @param typeName The registered name of the behavior.
 * @return The entity, or null.
 */
EntityId lowestWithBehaviorNamed(Scene& scene, std::string_view typeName);

/**
 * @brief Every behavior named @p typeName, each with its entity, the lowest slot first.
 *
 * @param scene    The scene to search.
 * @param typeName The registered name of the behavior.
 * @return One entry for each entity, with its first such behavior.
 */
std::vector<std::pair<EntityId, BehaviorBase*>> behaviorsNamed(Scene& scene, std::string_view typeName);

} // namespace Detail

/**
 * @brief The base of every gameplay behavior in C++ (docs/script/using.md).
 *
 * It is connected to the session just before onStart(), so its functions do not work in a constructor.
 */
class BehaviorBase {
    public:
        static constexpr float DEFAULT_FADE = 0.2f;  ///< How long playAnimation() and playBySpeed() take to fade to the new clip, in seconds.

    public:
        BehaviorBase() = default;
        virtual ~BehaviorBase() { clearSubscriptions(); }

        BehaviorBase(const BehaviorBase& other) = delete;
        BehaviorBase& operator=(const BehaviorBase& other) = delete;

        BehaviorBase(BehaviorBase && other) = delete;
        BehaviorBase& operator=(BehaviorBase && other) = delete;

    public:
        /**
         * @brief Called once, before any other hook, in the first frame in which the world is complete and the host plays it.
         */
        virtual void onStart() {}

        /**
         * @brief Called in every frame in which simulation time passed.
         *
         * @param dt Simulation seconds since the last frame. Always above 0.
         */
        virtual void onUpdate(float dt) {}

        /**
         * @brief Called in every frame, also while the game is paused.
         *
         * @param dt Real seconds since the last frame. Always above 0.
         */
        virtual void onRealtimeUpdate(float dt) {}

        /**
         * @brief Called in every fixed tick of simulation time.
         *
         * @param dt The length of a tick, in seconds.
         */
        virtual void onFixedUpdate(float dt) {}

        /**
         * @brief Called when this entity starts to touch another one, and neither is a trigger. It runs at the start of the next tick, when this entity's velocity has already changed.
         *
         * @param hit The contact. Its normal points from the other entity to this one.
         */
        virtual void onCollisionEnter(const Collision& hit) {}

        /**
         * @brief Called in every later tick while the two still touch and one of them is awake.
         *
         * @param hit The contact in this tick.
         */
        virtual void onCollisionStay(const Collision& hit) {}

        /**
         * @brief Called in the first tick in which the two no longer touch. An entity that is destroyed itself does not get it.
         *
         * @param hit Only `other` is set, and it may be dead.
         */
        virtual void onCollisionExit(const Collision& hit) {}

        /**
         * @brief Called when @p other starts to overlap this entity's trigger.
         *
         * @param other The entity that came in.
         */
        virtual void onTriggerEnter(EntityId other) {}

        /**
         * @brief Called in every later tick while @p other is still inside and one of the two is awake.
         *
         * @param other The entity that is inside.
         */
        virtual void onTriggerStay(EntityId other) {}

        /**
         * @brief Called in the first tick in which @p other is no longer inside.
         *
         * @param other The entity that left. It may be dead.
         */
        virtual void onTriggerExit(EntityId other) {}

        /**
         * @brief Called when the entity is destroyed, and when the session ends.
         */
        virtual void onDestroy() {}

        /**
         * @brief The name under which the BehaviorRegistry knows this type and scenes save it.
         *
         * @return The registered name.
         */
        virtual const char* typeName() const = 0;

        /**
         * @brief Let @p visitor go through the reflected fields. Behavior<T> writes this function.
         *
         * @param visitor Called once for each field, in the order of the reflect block.
         */
        virtual void visitFields(BehaviorFieldVisitor& visitor) {}

        /**
         * @brief Make a new behavior of this type with the same values in its reflected fields.
         *
         * @return Has not started and is not connected to a session.
         */
        virtual std::unique_ptr<BehaviorBase> clone() const = 0;

        /**
         * @brief The entity this behavior is attached to.
         *
         * @return Null before the behavior is connected to a session.
         */
        EntityId entity() const { return m_entity; }

    protected:
        /**
         * @brief This entity's component of type T, or null when it has none.
         * For another entity, call the functions of scene(). A null id is allowed there.
         *
         * @tparam T The component type.
         * @return The component, or nullptr.
         */
        template<typename T>
        T* tryGet() { return frame().scene.tryGet<T>(m_entity); }

        /// @copydoc tryGet()
        template<typename T>
        const T* tryGet() const { return frame().scene.tryGet<T>(m_entity); }

        /**
         * @brief This entity's component of type T, which must exist.
         *
         * @tparam T The component type.
         * @return The component.
         */
        template<typename T>
        T& get() { return frame().scene.get<T>(m_entity); }

        /// @copydoc get()
        template<typename T>
        const T& get() const { return frame().scene.get<T>(m_entity); }

        /**
         * @brief Whether this entity has a component of type T.
         *
         * @tparam T The component type.
         * @return True when it has one.
         */
        template<typename T>
        bool has() const { return frame().scene.has<T>(m_entity); }

        /**
         * @brief Add a component to this entity.
         *
         * @tparam T The entity must not have one yet.
         * @param component The component to store.
         * @return The component in the scene.
         */
        template<typename T>
        auto& add(T && component) {
            return frame().scene.add(m_entity, std::forward<T>(component));
        }

        /**
         * @brief This entity's component of type T. When it has none, a default one is added first.
         *
         * @tparam T The component type, with a default constructor.
         * @return The component.
         */
        template<typename T>
        T& getOrAdd() { return frame().scene.getOrAdd<T>(m_entity); }

        /**
         * @brief Where this entity is in the world now, including any move in this tick.
         *
         * @return The origin when it has no Transform.
         */
        glm::vec3 worldPosition() const { return worldPosition(m_entity); }

        /**
         * @brief Where another entity is in the world now, including any move in this tick.
         *
         * @param other The entity.
         * @return The origin when it is dead or has no Transform.
         */
        glm::vec3 worldPosition(EntityId other) const;

        /**
         * @brief How this entity is rotated in the world now, including any turn in this tick.
         *
         * @return No rotation when it has no Transform.
         */
        glm::quat worldRotation() const { return worldRotation(m_entity); }

        /**
         * @brief How another entity is rotated in the world now, including any turn in this tick.
         *
         * @param other The entity.
         * @return No rotation when it is dead or has no Transform.
         */
        glm::quat worldRotation(EntityId other) const;

        /**
         * @brief Find the entity called @p name among this one and everything below it.
         *
         * @param name The whole name, as in the Name component.
         * @return The entity, or null.
         */
        EntityId findPart(std::string_view name) const {
            return HierarchyOperations::findNamed(frame().scene, m_entity, name);
        }

        /**
         * @brief Find the nearest entity with a T among this one and everything below it.
         *
         * @tparam T The component type.
         * @return The entity, or null. Of two at the same depth, the first.
         */
        template<typename T>
        EntityId findPartWith() const {
            return HierarchyOperations::findInSelfOrDescendants<T>(frame().scene, m_entity);
        }

        /**
         * @brief This entity's behavior of type T.
         *
         * @tparam T A behavior with a VKM_BEHAVIOR block.
         * @return The first T on this entity, or nullptr.
         */
        template<typename T>
        T* findBehavior() { return findBehavior<T>(m_entity); }

        /**
         * @brief The behavior of type T on @p other.
         * Do not store the pointer, because the entity may be destroyed before the next hook.
         *
         * @tparam T A behavior with a VKM_BEHAVIOR block.
         * @param other A dead entity has no behavior.
         * @return The first T on @p other, or nullptr.
         */
        template<typename T>
        T* findBehavior(EntityId other) {
            BehaviorBase* found = Detail::findBehaviorNamed(frame().scene, other, Reflect::Traits<T>::NAME);
            return static_cast<T*>(handedOut(other, found));
        }

        /**
         * @brief Find the one T in the scene. Of several, the lowest slot.
         *
         * It goes through every entity with a ScriptComponent. The pointer stays valid as long as that entity lives.
         *
         * @tparam T A behavior with a VKM_BEHAVIOR block.
         * @return The behavior, or nullptr.
         */
        template<typename T>
        T* findInScene() {
            return findBehavior<T>(Detail::lowestWithBehaviorNamed(frame().scene, Reflect::Traits<T>::NAME));
        }

        /**
         * @brief Call @p fn for every entity that has a T, the lowest slot first.
         *
         * @tparam T  A behavior with a VKM_BEHAVIOR block.
         * @tparam Fn Callable as `fn(EntityId, T&)`.
         * @param fn  Gets the entity's first T.
         */
        template<typename T, typename Fn>
        void forEachBehavior(Fn&& fn) {
            const auto& named = Detail::behaviorsNamed(frame().scene, Reflect::Traits<T>::NAME);
            for (const auto& [id, behavior] : named) {
                fn(id, static_cast<T&>(*handedOut(id, behavior)));
            }
        }

        /**
         * @brief The scene that this behavior's entity is in.
         *
         * @return The session's scene.
         */
        Scene& scene() { return frame().scene; }

        /**
         * @brief The loaded assets.
         *
         * @return The session's resource manager.
         */
        ResourceManager& resources() { return frame().resources; }

        /**
         * @brief Sends events, at once (emit) or later (enqueue). To listen, use subscribe().
         *
         * @return A sender for the session's event bus.
         */
        EventSender events() { return EventSender(frame().events); }

        /**
         * @brief The render settings and the player's window settings.
         *
         * @return The session's Graphics.
         */
        Graphics& graphics() { return frame().graphics; }

        /**
         * @brief The player's master volume.
         *
         * @return The session's Sound.
         */
        Sound& sound() { return frame().sound; }

        /**
         * @brief The game's project.json.
         *
         * @return In the editor it has the settings as they are edited.
         */
        const Project& project() const { return frame().project; }

        /**
         * @brief The path of a file that this game keeps on the player's machine, such as a save (Roots::playerFile).
         *
         * @param name Such as "progress.json".
         * @return The absolute path. The folder is made when the file is first written (writeOwnFile).
         */
        std::filesystem::path playerFile(std::string_view name) const {
            return Roots::playerFile(project().name, name);
        }

        /**
         * @brief Whether @p action was pressed just now.
         *
         * In onFixedUpdate, the input is the command that drives this entity. Elsewhere it is this frame's.
         *
         * @param action An action from project.json. Any other name is never pressed.
         * @return True in the frame or tick in which it was pressed.
         */
        bool pressed(std::string_view action) const;

        /**
         * @brief Whether @p action is held down, by the same input as pressed().
         *
         * @param action An action from project.json.
         * @return True while its value is at least 0.5 or at most -0.5.
         */
        bool held(std::string_view action) const;

        /**
         * @brief Whether @p action was released just now, by the same input as pressed().
         *
         * @param action An action from project.json.
         * @return True in the frame or tick in which it was released.
         */
        bool released(std::string_view action) const;

        /**
         * @brief The value of @p action, from the same input as pressed().
         *
         * @param action An action from project.json.
         * @return The sum of its bindings' scales, from -1 to 1; 0 for an unknown name.
         */
        float axis(std::string_view action) const;

        /**
         * @brief Turn a move on the ground into the direction in which the player looks (InputCommand::view).
         * When the player looks straight down, forward is toward the top of the screen.
         *
         * @param right   From -1 to 1, such as axis("Move/Right").
         * @param forward From -1 to 1.
         * @return The move in world space, level and at most 1 long.
         */
        glm::vec3 alongView(float right, float forward) const;

        /**
         * @brief The whole input: the pointer, typed text and the player's bindings. For actions, use pressed(), held(), released() and axis().
         *
         * @return The session's input.
         */
        GameInput input() { return GameInput(frame().input, frame().cursor); }

        /**
         * @brief The network session. Offline it answers as for a game that runs only on this machine.
         *
         * @return The session.
         */
        GameNet net() { return GameNet(frame().net); }

        /**
         * @brief The real time and the simulation time, with the game's own pause and time scale.
         *
         * @return The session's clock.
         */
        GameClock clock() { return GameClock(frame().clock); }

        /// @copydoc clock()
        const GameClock clock() const { return GameClock(frame().clock); }

        /**
         * @brief The window, to read its mode and size. To place something over the world use screen(), and to change the window use graphics().
         *
         * @return The window, or nullptr on a host that draws nothing.
         */
        const Platform::Window* window() const { return frame().window.get(); }

        /**
         * @brief Draws lines and shapes in the world for debugging. One that is drawn in onFixedUpdate stays until the next tick.
         *
         * @return The host's DebugDraw, or one that draws nothing.
         */
        DebugDraw& debugDraw() { return frame().debug ? *frame().debug : DebugDraw::inert(); }

        /// The camera that the frame is seen through. Null when no camera is active.
        EntityId camera() const;

        /**
         * @brief The view through the active camera, between the screen and the world. It covers the part of the window that shows the scene.
         *
         * @return Not valid() on a host that draws nothing, or when no camera is active.
         */
        ScreenView screen() const;

        /**
         * @brief The ray from the camera through the cursor.
         *
         * @return No value when the cursor is outside the view or there is no view.
         */
        std::optional<Math::Ray> pointerRay() const;

        /**
         * @brief Find the nearest body along a ray, without this entity (raycast).
         *
         * @param from      In world space.
         * @param direction Of any length but zero.
         * @param distance  In meters.
         * @param filter    Which bodies can be hit. Its `ignore` is set to this entity.
         * @return No value when nothing was hit.
         */
        std::optional<RayHit> cast(
            const glm::vec3& from,
            const glm::vec3& direction,
            float distance,
            QueryFilter filter = {}
        ) const;

        /**
         * @brief Find every body that overlaps a sphere, without this entity (Vkm::Engine::overlapSphere).
         *
         * @param center In world space.
         * @param radius In meters.
         * @param found  Replaced by the bodies, the lowest slot first.
         * @param filter Which bodies can be found. Its `ignore` is set to this entity.
         */
        void overlapSphere(
            const glm::vec3& center,
            float radius,
            std::vector<EntityId>& found,
            QueryFilter filter = {}
        ) const;

        /**
         * @brief The water at @p point (WaterData::at).
         *
         * In onFixedUpdate this is the water of the tick, and elsewhere the water that the frame draws.
         *
         * @param point In world space.
         * @return `found` is false when the point is in no water and above none.
         */
        WaterSample waterAt(const glm::vec3& point) const;

        /**
         * @brief Whether this machine computes what happens to this entity. Check it before you write a Transform or a velocity.
         *
         * @return Always true offline and on a server. On a client, true for what it predicts (NetSession::simulates).
         */
        bool isSimulated() const { return frame().net.simulates(frame().scene, m_entity); }

        /**
         * @brief Whether this entity belongs to the player at this machine. Check it before you change the camera, the cursor or the HUD.
         *
         * @return Never true on a server. Offline, true for every entity unless the game's spawn code gave the player one (NetSession::isMine).
         */
        bool isMine() const { return frame().net.isMine(m_entity); }

        /**
         * @brief Whether the current tick is repeated, after a wrong prediction. A sound or an animation must not start again then.
         *
         * @return Always false offline and on a server.
         */
        bool isReplaying() const { return frame().net.isReplaying(); }

        /**
         * @brief Whether this machine decides what is true for everyone.
         *
         * @return True offline and on a server.
         */
        bool isAuthority() const;

        /**
         * @brief The time of the world as the authority counts it, for things that must look the same for every player (NetSession::worldTime).
         *
         * @return Simulation seconds.
         */
        double worldTime() const;

        /**
         * @brief Whether a splash or a loading screen covers the world (SceneChange::covered). The new world already runs while it is covered.
         *
         * @return True while the world is covered.
         */
        bool isCovered() const { return frame().sceneChange.covered(); }

        /**
         * @brief The input that drives this entity in the current tick.
         *
         * @return The command. Nothing is pressed for an entity that this end has no player for.
         */
        const InputCommand& command() const { return frame().net.commandFor(m_entity); }

        /**
         * @brief Create an entity called @p name, only on this machine.
         *
         * A repeated tick creates it again, so in onFixedUpdate check isReplaying() first.
         *
         * @param name   Cut off where the Name component is full.
         * @param parent The entity to put it under. May be null.
         * @return The new entity.
         */
        EntityId spawn(std::string_view name, EntityId parent = {});

        /**
         * @brief Attach a new T to @p other. Its functions work at once, and it starts in the next pass at the latest.
         *
         * @tparam T A behavior with a VKM_BEHAVIOR block and a default constructor.
         * @param other Must be alive.
         * @return The new behavior.
         */
        template<typename T>
        T& addBehavior(EntityId other) {
            T& added = ::Vkm::Engine::addBehavior<T>(frame().scene, other);
            handedOut(other, &added);
            return added;
        }

        /**
         * @brief Create the prefab that a PrefabRef field names, only on this machine.
         *
         * A repeated tick creates it again, so in onFixedUpdate check isReplaying() first.
         *
         * @param prefab The field with the prefab's file.
         * @param at     The place of its root in the world.
         * @param parent An entity for it to move with. May be null.
         * @return The root, or null when nothing was created.
         */
        EntityId instantiate(const PrefabRef& prefab, const Transform& at, EntityId parent = {});

        /**
         * @brief Create the prefab that a PrefabRef field names, here and on every client. Only the authority may do this (isAuthority()).
         *
         * @param prefab The field with the prefab's file.
         * @param at     The place of its root in the world.
         * @return The root, or null when nothing was created.
         */
        EntityId instantiateShared(const PrefabRef& prefab, const Transform& at);

        /**
         * @brief Play @p clip once at the place @p at. A repeated tick plays nothing.
         *
         * @param clip   With none, or one that is no longer loaded, nothing is heard.
         * @param at     In world space.
         * @param volume The gain, as a factor.
         * @param spread How much the pitch and the volume change at random. With 0.1, each by up to a tenth.
         */
        void playSoundAt(
            AudioClipHandle clip,
            const glm::vec3& at,
            float volume = 1.0f,
            float spread = 0.0f
        ) {
            sendSound(clip, at, volume, spread, {});
        }

        /**
         * @brief Play @p clip once at the place of this entity, whose own body does not muffle it.
         *
         * @param clip   As for playSoundAt().
         * @param volume The gain, as a factor.
         * @param spread As for playSoundAt().
         */
        void playSound(AudioClipHandle clip, float volume = 1.0f, float spread = 0.0f) {
            sendSound(clip, worldPosition(), volume, spread, entity());
        }

        /**
         * @brief Destroy @p target and everything below it, after the hooks have run.
         *
         * @param target The entity to destroy.
         */
        void destroy(EntityId target) { m_ctx->pendingDestroy.push_back(target); }

        /**
         * @brief Destroy this behavior's entity and everything below it, after the hooks have run.
         */
        void destroy() { destroy(m_entity); }

        /**
         * @brief Destroy @p target and everything below it after @p seconds. A repeated tick does nothing.
         *
         * @param target  The entity to destroy.
         * @param seconds Counted in fixed ticks. A second call for the same entity replaces it.
         */
        void destroyAfter(EntityId target, float seconds);

        /**
         * @brief Destroy this behavior's entity after @p seconds.
         *
         * @param seconds As above.
         */
        void destroyAfter(float seconds) { destroyAfter(m_entity, seconds); }

        /**
         * @brief Call @p fn once after @p seconds, unless this behavior is destroyed first. A repeated tick does nothing.
         *
         * @param seconds Counted in fixed ticks.
         * @param fn      If it throws, the behavior is disabled.
         */
        template<typename Fn>
        void after(float seconds, Fn&& fn) {
            if (isReplaying()) return;
            m_after.push_back(Delayed{seconds, std::function<void()>(std::forward<Fn>(fn))});
        }

        /**
         * @brief Fade the nearest Animator on this entity or below it to @p clip. A repeated tick does nothing.
         *
         * @param clip        With none, or one that is no longer loaded, nothing changes.
         * @param fadeSeconds How long the fade takes.
         * @param end         Whether the clip repeats or stays at its last pose.
         * @return Whether an Animator took the clip.
         */
        bool playAnimation(
            AnimationClipHandle clip,
            float fadeSeconds = DEFAULT_FADE,
            AnimationEnd end = AnimationEnd::Loop
        );

        /**
         * @brief Fade the nearest Animator on this entity or below it to its clip for @p speed (Animator::clipForSpeed), and repeat that clip. A repeated tick does nothing.
         *
         * @param speed       In the unit of the Animator's speed clips, such as CharacterController::measuredSpeed.
         * @param fadeSeconds How long the fade takes.
         * @return Whether an Animator took a clip.
         */
        bool playBySpeed(float speed, float fadeSeconds = DEFAULT_FADE);

        /**
         * @brief Find the entity called @p name in the whole scene. Of several, the lowest slot.
         *
         * @param name The whole name, as in the Name component.
         * @return The entity, or null.
         */
        EntityId findNamed(std::string_view name) const;

        /**
         * @brief Load another scene in place of the current one, at the end of the frame. The last call in a frame counts. The game's own pause stays on in the new world (GameClock::setPaused).
         *
         * @param scenePath The scene's file, from the project's root. Nothing happens for an empty path or for a scene that already failed to load from this world, which is logged once.
         */
        void loadScene(const std::string& scenePath) {
            frame().sceneChange.load(scenePath, frame().scene.epoch());
        }

        /**
         * @brief Start the current scene again, as loadScene() does. If both are called in one frame, loadScene() counts.
         */
        void restartScene() { frame().sceneChange.restart(frame().scene.epoch()); }

        /// Leave the game at the end of the frame. In the editor only the play session ends.
        void quit() { frame().sceneChange.quit(); }

        /**
         * @brief Call @p callback for every event of the type that it takes, until this behavior is destroyed or the session ends.
         *
         * @tparam Fn Must not be generic, because its parameter says which event it wants.
         * @param callback Takes `const Event&`. If it throws, the error is reported, and the behavior is not disabled.
         */
        template<typename Fn>
        void subscribe(Fn&& callback) {
            using Event = typename Detail::ListenerEvent<std::decay_t<Fn>>::type;
            std::function<void(const Event&)> listener = std::forward<Fn>(callback);
            // Null only before the behavior is connected, so this call came from a constructor.
            if (!m_ctx) {
                LOG_ERROR_C(
                    "SCRIPT",
                    "A behavior subscribed before it started; "
                    "subscribe() belongs in onStart(), not the constructor"
                );
                return;
            }
            // An exception would otherwise go through the event bus and end the frame.
            EventBus* events    = &frame().events;
            const ListenerId id = events->subscribe<Event>(
                [this, listener = std::move(listener)](const Event& event) {
                    runGuarded("event listener", [&] { listener(event); });
                }
            );
            m_subscriptions.push_back([events, id]() { events->unsubscribe<Event>(id); });
        }

        /**
         * @brief Call @p fn at every click on @p button (UI::button), until this behavior is destroyed.
         *
         * @param button The button's entity.
         * @param fn     Called without arguments.
         */
        template<typename Fn>
        void onClick(EntityId button, Fn&& fn) {
            subscribe([button, fn = std::forward<Fn>(fn)](const UIClickEvent& click) mutable {
                if (click.entity == button) fn();
            });
        }

        /**
         * @brief Call @p fn whenever @p control changes, until this behavior is destroyed.
         *
         * @param control The control's entity.
         * @param fn      Gets the new value, a float: a slider's, 1 or 0 for a toggle, the index for a choice.
         */
        template<typename Fn>
        void onChange(EntityId control, Fn&& fn) {
            subscribe([control, fn = std::forward<Fn>(fn)](const UIValueEvent& change) mutable {
                if (change.entity == control) fn(change.value);
            });
        }

    private:
        friend class BehaviorSystem;

        /// A call that after() asked for, and the seconds that are left.
        struct Delayed {
            float                 seconds = 0.0f;
            std::function<void()> fn;
        };

    private:
        /**
         * @brief Send the request of playSoundAt() or playSound().
         *
         * @param clip   With none, or one that is no longer loaded, nothing is sent.
         * @param at     In world space.
         * @param volume The gain, as a factor.
         * @param spread As for playSoundAt().
         * @param from   For PlaySoundEvent::from.
         */
        void sendSound(AudioClipHandle clip, const glm::vec3& at, float volume, float spread, EntityId from);

        /**
         * @brief Run @p fn, and report what it throws as an error of this behavior.
         *
         * @param hookName Named in the report after the behavior's type.
         * @param fn       The gameplay code to run.
         * @return Whether @p fn threw.
         */
        template<typename Fn>
        bool runGuarded(const char* hookName, Fn&& fn) {
            try {
                fn();
                return false;
            } catch (const std::exception& e) {
                reportError("Behavior", hookLabel(hookName), e.what());
            } catch (...) {
                reportError("Behavior", hookLabel(hookName), "non-std exception");
            }
            return true;
        }

        /**
         * @brief Connect @p found to this session, so that its functions work although it has not started yet.
         *
         * @param entity Has the behavior.
         * @param found  May be null.
         * @return The same @p found.
         */
        BehaviorBase* handedOut(EntityId entity, BehaviorBase* found) const {
            if (found && !found->m_ctx) found->bindContext(entity, *m_ctx);
            return found;
        }

        /**
         * @brief The session's frame.
         *
         * @return From BehaviorContext.
         */
        FrameContext& frame() const { return *m_ctx->frame; }

        /**
         * @brief The text "Type / hook" for an error report.
         *
         * @param hookName The hook or the callback that threw.
         * @return The text.
         */
        std::string hookLabel(const char* hookName) const {
            return std::string(typeName()) + " / " + hookName;
        }

        /**
         * @brief Connect this behavior to its entity and the session, before onStart.
         *
         * @param entity  Has this behavior.
         * @param context Stays the same for the whole session.
         */
        void bindContext(EntityId entity, BehaviorContext& context) {
            m_entity = entity;
            m_ctx    = &context;
        }

        /**
         * @brief Remove every listener from subscribe() and every call from after(). BehaviorSystem::fireDestroy() calls this while the event bus still exists.
         */
        void clearSubscriptions() {
            for (auto& unsubscribe : m_subscriptions) unsubscribe();
            m_subscriptions.clear();
            m_after.clear();
        }

    private:
        EntityId         m_entity{};
        BehaviorContext* m_ctx = nullptr;

        std::vector<Delayed> m_after;

        std::vector<std::function<void()>> m_subscriptions;
        bool                               m_started  = false;
        bool                               m_disabled = false;
};

} // namespace Vkm::Engine

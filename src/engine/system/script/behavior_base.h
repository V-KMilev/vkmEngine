#pragma once

#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_log/logger.h"

#include "base/container/type_values.h"
#include "base/event/event_bus.h"
#include "core/graphics.h"
#include "core/player_settings.h"
#include "base/math/ray.h"
#include "base/reflect/reflect.h"
#include "core/frame_context.h"
#include "debug/draw/debug_draw.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/animation/animation_end.h"
#include "ecs/component/physics/stance.h"
#include "ecs/entity.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/prefab_ref.h"
#include "net/net_session.h"
#include "vkm_platform/window/window.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "system/physics/physics_events.h"
#include "system/physics/query.h"
#include "system/script/behavior_context.h"
#include "system/script/game_handles.h"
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
struct WeatherSample;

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

/// The name of the component T in an error: its reflect block's, or the compiler's own spelling where it has none.
template<typename T>
const char* componentName() {
    if constexpr (Reflect::IS_REFLECTED<T>) return Reflect::Traits<T>::NAME;
    else return typeid(T).name();
}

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
 * @brief The entity that has a behavior named @p typeName.
 *
 * Of several, the lowest slot.
 *
 * @param scene    The scene to search.
 * @param typeName The registered name of the behavior.
 * @return The entity, or null.
 */
EntityId lowestWithBehaviorNamed(Scene& scene, std::string_view typeName);

/**
 * @brief Add every behavior named @p typeName to @p list, each with its entity, the lowest slot first.
 *
 * @param scene    The scene to search.
 * @param typeName The registered name of the behavior.
 * @param list     Gets one entry for each entity, with its first such behavior, after what it holds.
 */
void appendNamed(Scene& scene, std::string_view typeName, NamedBehaviors& list);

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
         * @brief Called when this entity starts to touch another one, and neither is a trigger.
         *
         * It runs at the start of the next tick, when this entity's velocity has already changed. One that is so fast that it went through a loose body within the tick has kept its velocity.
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
         * @brief Called in the first tick in which the two no longer touch.
         *
         * An entity that is destroyed itself does not get it.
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
         * @brief Called when the entity is destroyed, and when its scene ends: another one loads, the game stops or its module is reloaded.
         */
        virtual void onDestroy() {}

        /**
         * @brief The name under which the BehaviorRegistry knows this type and scenes save it.
         *
         * @return The registered name.
         */
        virtual const char* typeName() const = 0;

        /**
         * @brief Let @p visitor go through the reflected fields.
         *
         * Behavior<T> writes this function.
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
         *
         * Do not keep the pointer. It may move when a T is added or removed on any entity, as by instantiate().
         *
         * @tparam T The component type.
         * @return The component, or nullptr.
         */
        template<typename T>
        T* tryGet() { return tryGet<T>(m_entity); }

        /// @copydoc tryGet()
        template<typename T>
        const T* tryGet() const { return tryGet<T>(m_entity); }

        /**
         * @brief Another entity's component of type T, or null when it has none.
         *
         * @tparam T The component type.
         * @param other A null or dead one has none.
         * @return The component, or nullptr.
         */
        template<typename T>
        T* tryGet(EntityId other) { return frame().scene.tryGet<T>(other); }

        /// @copydoc tryGet(EntityId)
        template<typename T>
        const T* tryGet(EntityId other) const { return frame().scene.tryGet<T>(other); }

        /**
         * @brief This entity's component of type T, which must exist.
         *
         * When there is none, it throws an error that names the entity and T, which ends the hook and turns this behavior off. Where there may be none, use tryGet(). Do not keep the reference, for the reason given at tryGet().
         *
         * @tparam T The component type.
         * @return The component.
         */
        template<typename T>
        T& get() { return get<T>(m_entity); }

        /// @copydoc get()
        template<typename T>
        const T& get() const { return get<T>(m_entity); }

        /**
         * @brief Another entity's component of type T, which must exist.
         *
         * @tparam T The component type.
         * @param other The entity. A null or dead one has none, so it throws too.
         * @return The component.
         */
        template<typename T>
        T& get(EntityId other) {
            if (T* found = tryGet<T>(other)) return *found;
            throwLacking(other, Detail::componentName<T>());
        }

        /// @copydoc get(EntityId)
        template<typename T>
        const T& get(EntityId other) const {
            if (const T* found = tryGet<T>(other)) return *found;
            throwLacking(other, Detail::componentName<T>());
        }

        /**
         * @brief Whether this entity has a component of type T.
         *
         * @tparam T The component type.
         * @return True when it has one.
         */
        template<typename T>
        bool has() const { return has<T>(m_entity); }

        /**
         * @brief Whether another entity has a component of type T.
         *
         * @tparam T The component type.
         * @param other A null or dead one has none.
         * @return True when it has one.
         */
        template<typename T>
        bool has(EntityId other) const { return frame().scene.has<T>(other); }

        /**
         * @brief Add a component to this entity, which must not have a T yet.
         *
         * When it has one, this throws an error that names the entity and T, as get() does. Where it may have one, use getOrAdd().
         *
         * @tparam T The component type.
         * @param component The component to store.
         * @return The component in the scene.
         */
        template<typename T>
        auto& add(T && component) {
            using U = std::remove_cv_t<std::remove_reference_t<T>>;
            if (has<U>()) throwHaving(Detail::componentName<U>());
            return frame().scene.add(m_entity, std::forward<T>(component));
        }

        /**
         * @brief This entity's component of type T.
         *
         * When it has none, a default one is added first.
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
         * The log warns once a session of a name that is not there. Find a part that only some entities have with findPartWith(), or look for it only where a field of the behavior says that it is there.
         *
         * @param name The whole name, as in the Name component.
         * @return The entity, or null.
         */
        EntityId findPart(std::string_view name) const { return findPart(m_entity, name); }

        /**
         * @brief Find the entity called @p name among @p root and everything below it, as a part of a part.
         *
         * @param root A null or dead one has no parts, and is not warned of.
         * @param name The whole name, as in the Name component.
         * @return The entity, or null.
         */
        EntityId findPart(EntityId root, std::string_view name) const;

        /**
         * @brief Find the nearest entity with a T among this one and everything below it.
         *
         * @tparam T The component type.
         * @return The entity, or null. Of two at the same depth, the first.
         */
        template<typename T>
        EntityId findPartWith() const { return findPartWith<T>(m_entity); }

        /**
         * @brief Find the nearest entity with a T among @p root and everything below it.
         *
         * @tparam T The component type.
         * @param root A null or dead one has no parts.
         * @return The entity, or null. Of two at the same depth, the first.
         */
        template<typename T>
        EntityId findPartWith(EntityId root) const {
            return HierarchyOperations::findInSelfOrDescendants<T>(frame().scene, root);
        }

        /**
         * @brief Call @p fn for every T on this entity and everything below it, parents first.
         *
         * @tparam T  The component type.
         * @tparam Fn Callable as `fn(EntityId, T&)`.
         * @param fn  Gets the part and its T.
         */
        template<typename T, typename Fn>
        void forEachPartWith(Fn&& fn) {
            Scene& scene = frame().scene;
            for (const EntityId part : HierarchyOperations::collectSubtree(scene, m_entity)) {
                if (T* found = scene.tryGet<T>(part)) fn(part, *found);
            }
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
         *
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
         * @brief Find the one T in the scene.
         *
         * Of several, the lowest slot.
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
            NamedBehaviors& named = m_ctx->named;
            const size_t    begin = named.size();
            Detail::appendNamed(frame().scene, Reflect::Traits<T>::NAME, named);
            const size_t end = named.size();
            // By place, as a call that fn makes adds after end. One that throws leaves its part, which gather() clears.
            for (size_t at = begin; at < end; ++at) {
                const auto [id, behavior] = named[at];
                fn(id, static_cast<T&>(*handedOut(id, behavior)));
            }
            named.resize(begin);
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
         * @brief Sends events, at once (emit) or later (enqueue).
         *
         * To listen, use subscribe(). A repeated tick sends its events again, so ask isReplaying() before one that must be heard once.
         *
         * @return A sender for the session's event bus.
         */
        EventSender events() { return EventSender(frame().events); }

        /**
         * @brief The game's look and its screenshots.
         *
         * What the player chose over the look is playerSettings().
         *
         * @return The session's Graphics.
         */
        Graphics& graphics() { return frame().graphics; }

        /**
         * @brief What the player chose, such as the volume and the field of view.
         *
         * A UISetting shows and sets each without code.
         */
        const PlayerSettings& playerSettings() const { return frame().player.settings(); }

        /**
         * @brief Change what the player chose, as a settings screen does: playerSettings(), changed (PlayerStore::set).
         *
         * The runtime keeps it for the next start.
         */
        void setPlayerSettings(PlayerSettings chosen) { frame().player.set(std::move(chosen)); }

        /**
         * @brief The value of the game's own choice named @p name, such as its crosshair: the player's pick, else the project's (Project::choices).
         *
         * @param name One of the project's choices. Another reads 0, with one warning for each name.
         * @return As a UISetting with Game sets it: a slider's value, a toggle's 1 or 0, or a choice's index.
         */
        float choice(std::string_view name);

        /**
         * @brief The game's project.json.
         *
         * @return In the editor it has the settings as they are edited.
         */
        const Project& project() const { return frame().project; }

        /**
         * @brief The session's one T, made on first use: kept through loadScene() and restartScene(), dropped at Stop, a code reload and quit.
         *
         * It is this machine's own: it is never sent, and a replayed tick does not roll it back. See docs/script/using.md, "Carried state".
         *
         * @tparam T Any type with a default constructor.
         * @return The value, at the same address until it is dropped.
         */
        template<typename T>
        T& carried() { return frame().carried.value<T>(); }

        /**
         * @brief The path of a file that this game keeps on the player's machine, such as a save (Roots::playerFile).
         *
         * @param name Such as "progress.json".
         * @return The absolute path. The folder is made when the file is first written (writeOwnFile).
         */
        std::filesystem::path playerFile(std::string_view name) const {
            return Roots::playerFile(project().playerFolderOrName(), name);
        }

        /**
         * @brief Whether @p action was pressed just now.
         *
         * In onFixedUpdate, and in what after() calls, the input is the command that drives this entity. Elsewhere it is this frame's.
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
         *
         * When the player looks straight down, forward is toward the top of the screen.
         *
         * @param right   From -1 to 1, such as axis("Move/Right").
         * @param forward From -1 to 1.
         * @return The move in world space, level and at most 1 long.
         */
        glm::vec3 alongView(float right, float forward) const;

        /**
         * @brief The whole input: the pointer, typed text and the player's bindings.
         *
         * For actions, use pressed(), held(), released() and axis().
         *
         * @return The session's input.
         */
        GameInput input() { return GameInput(frame().input, frame().cursor); }

        /**
         * @brief The network session.
         *
         * Offline it answers as for a game that runs only on this machine.
         *
         * @return The session.
         */
        GameNet net() { return GameNet(frame().net, frame().scene); }

        /**
         * @brief The real time and the simulation time, with the game's own pause and time scale.
         *
         * @return The session's clock.
         */
        GameClock clock() { return GameClock(frame().clock); }

        /// @copydoc clock()
        const GameClock clock() const { return GameClock(frame().clock); }

        /**
         * @brief The window, to read its mode and size.
         *
         * To place something over the world use screen(), and the player changes the window (PlayerSettings::window).
         *
         * @return The window, or nullptr on a host that draws nothing.
         */
        const Platform::Window* window() const { return frame().window.get(); }

        /**
         * @brief Draws lines and shapes in the world for debugging.
         *
         * One that is drawn in onFixedUpdate stays until the next tick.
         *
         * @return The host's DebugDraw, or one that draws nothing.
         */
        DebugDraw& debugDraw() { return frame().debug ? *frame().debug : DebugDraw::inert(); }

        /**
         * @brief The camera that the frame is seen through.
         *
         * Null when no camera is active.
         */
        EntityId camera() const;

        /**
         * @brief See the frame through another camera from now on: turn it on (Camera::active), and every other one off.
         *
         * @param lens Must have a Camera, or this throws as get() does.
         */
        void setCamera(EntityId lens);

        /**
         * @brief The view through the active camera, between the screen and the world.
         *
         * It covers the part of the window that shows the scene.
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
         * @brief Find the nearest body along a ray (raycast).
         *
         * @param from      In world space.
         * @param direction Of any length but zero.
         * @param distance  In meters.
         * @param filter    Which bodies can be hit. Its `ignore` is this entity unless it names another, such as the player who holds this gun.
         * @return No value when nothing was hit.
         */
        std::optional<RayHit> cast(
            const glm::vec3& from,
            const glm::vec3& direction,
            float distance,
            QueryFilter filter = {}
        ) const;

        /**
         * @brief Find every body that overlaps a sphere (Vkm::Engine::overlapSphere).
         *
         * @param center In world space.
         * @param radius In meters.
         * @param found  Replaced by the bodies, the lowest slot first.
         * @param filter Which bodies can be found. Its `ignore` is as for cast().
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
         * @brief The weather at @p point: what falls on it, the wind, and what lies there (Vkm::Engine::weatherAt).
         *
         * @param point  In world space.
         * @param filter Which bodies keep the weather off. Its `ignore` is as for cast(): for the place of another character, name that character, or its own body keeps the rain off.
         */
        WeatherSample weatherAt(const glm::vec3& point, QueryFilter filter = {}) const;

        /**
         * @brief Whether this machine computes what happens to this entity.
         *
         * Check it before you write a Transform or a velocity.
         *
         * @return Always true offline and on a server. On a client, true for what it predicts and for what the server never tells of (NetSession::simulates).
         */
        bool isSimulated() const { return isSimulated(m_entity); }

        /**
         * @brief Whether this machine computes what happens to another entity.
         *
         * @param other The entity.
         * @return As for isSimulated(). A client computes nothing for a null one.
         */
        bool isSimulated(EntityId other) const { return frame().net.simulates(frame().scene, other); }

        /**
         * @brief Whether this entity belongs to the player at this machine.
         *
         * Check it before you use the camera or the cursor for this entity. A part of what the player drives, such as a gun, is theirs too (NetSession::ownerOf). No player drives the entity of a HUD or a menu, so its behavior asks GameNet::localEntity().
         *
         * @return Never true on a server. Offline, true for every entity unless the game's spawn code gave the player one (NetSession::isMine).
         */
        bool isMine() const { return isMine(m_entity); }

        /**
         * @brief Whether another entity belongs to the player at this machine.
         *
         * @param other The entity.
         * @return As for isMine().
         */
        bool isMine(EntityId other) const { return frame().net.isMine(frame().net.ownerOf(frame().scene, other)); }

        /**
         * @brief Whether the current tick is repeated, after a wrong prediction.
         *
         * Ask before something of your own that must happen once, such as counting a shot or sending an event. The calls that play, wait or make something ask by themselves, and so does net().send().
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
         * @brief worldTime() as a number of ticks, to draw at random alike at every end.
         *
         * In a fixed tick it is the same at every end. command().tick and clock().tick() are not: each end counts its own.
         *
         * @return The nearest whole tick.
         */
        uint64_t worldTick() const;

        /**
         * @brief Whether a splash or a loading screen covers the world (SceneChange::covered).
         *
         * A world played alone starts behind it, and then stands still until the screen begins to lift. A server's runs on.
         *
         * @return True while the world is covered.
         */
        bool isCovered() const;

        /**
         * @brief How long the player has seen this world: its simulation seconds since the splash or the loading screen lifted off it (SceneChange::playTime).
         *
         * A timer the player must see counts by it. In a network game each end counts its own, and worldTime() is the time that all share.
         *
         * @return 0 until then, and in the editor until Play. It stands while time does, and starts again with each world.
         */
        double playTime() const;

        /**
         * @brief The input that drives this entity in the current tick.
         *
         * A part of what a player drives, such as a gun, gets the player's (NetSession::ownerOf).
         *
         * @return The command. Nothing is pressed for an entity that this end has no player for.
         */
        const InputCommand& command() const { return command(m_entity); }

        /**
         * @brief The input that drives another entity in the current tick.
         *
         * The calls of input() read an action out of it, as in `input().pressed(command(player), "Fire")`.
         *
         * @param other The entity.
         * @return As for command().
         */
        const InputCommand& command(EntityId other) const {
            return frame().net.commandFor(frame().net.ownerOf(frame().scene, other));
        }

        /**
         * @brief Create an entity called @p name, only on this machine: a server tells no client of it (NetLocal).
         *
         * It has no Transform yet. Give it one, and what else it needs, with scene().add().
         *
         * What a repeated tick creates is destroyed at the end of that tick, because the tick created it when it ran live. So create what you keep in onStart or onUpdate, which are never repeated.
         *
         * @param name   Cut off where the Name component is full.
         * @param parent The entity to put it under. May be null. One that is destroyed is an error, as for get().
         * @return The new entity.
         */
        EntityId spawn(std::string_view name, EntityId parent = {});

        /**
         * @brief Attach a new T to @p other.
         *
         * Its functions work at once, and it starts in the next pass at the latest.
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
         * @brief Create the prefab that a PrefabRef field names, only on this machine: a server tells no client of it (NetLocal).
         *
         * What a repeated tick creates is destroyed at the end of that tick, because the tick created it when it ran live. So create what you keep in onStart or onUpdate, which are never repeated.
         *
         * @param prefab The field with the prefab's file.
         * @param at     The place of its root: under @p parent, as of any child, or in the world when there is none.
         * @param parent The entity to put it under. May be null. One that is destroyed is an error, as for get().
         * @return The root, or null when nothing was created.
         */
        EntityId instantiate(const PrefabRef& prefab, const Transform& at, EntityId parent = {});

        /**
         * @brief Create the prefab that a PrefabRef field names, here and on every client.
         *
         * Only the authority may do this (isAuthority()).
         *
         * @param prefab The field with the prefab's file.
         * @param at     The place of its root in the world.
         * @return The root, or null when nothing was created.
         */
        EntityId instantiateShared(const PrefabRef& prefab, const Transform& at);

        /**
         * @brief Create the prefab that a PrefabRef field names on a surface that was hit, only on this machine: its forward into the surface, turned at random about it.
         *
         * On a body that moves (a Rigidbody that is not Static) it rides the body, and its decals that land on Scenery land on what moves instead, so the body wears them and the ground under it stays clean. A repeated tick creates nothing, as a mark is an effect, as a sound is.
         *
         * @param prefab The field with the prefab's file.
         * @param struck What was hit, such as a RayHit's entity. On one this machine does not hold, nothing is created. May be null.
         * @param point  In the world.
         * @param normal Out of the surface, in the world, of any length but zero.
         * @return The root, or null when nothing was created.
         */
        EntityId instantiateOn(const PrefabRef& prefab, EntityId struck, const glm::vec3& point, const glm::vec3& normal);

        /**
         * @brief Keep @p made among the newest @p most kept this way from its prefab, and destroy the one that falls out.
         *
         * Each call costs the same, however many are kept.
         *
         * One destroyed another way keeps its place until @p most more are kept. A new scene starts with none. A repeated tick keeps nothing.
         *
         * @param made The root of a prefab instance. Anything else is not kept.
         * @param most How many stay.
         */
        void keepNewest(EntityId made, size_t most);

        /**
         * @brief Play @p clip once at the place @p at.
         *
         * A repeated tick plays nothing.
         *
         * @param clip   With none, or one that is no longer loaded, nothing is heard.
         * @param at     In world space.
         * @param volume The gain, as a factor.
         * @param spread How much the pitch and the volume change at random. With 0.1, each by up to a tenth.
         */
        void playSoundAt(AudioClipHandle clip, const glm::vec3& at, float volume = 1.0f, float spread = 0.0f);

        /**
         * @brief Play @p clip once at the place of this entity, whose own body does not muffle it.
         *
         * @param clip   As for playSoundAt().
         * @param volume The gain, as a factor.
         * @param spread As for playSoundAt().
         */
        void playSound(AudioClipHandle clip, float volume = 1.0f, float spread = 0.0f);

        /**
         * @brief Play @p clip once with no place, the same wherever the ear is, as for a menu's click.
         *
         * @param clip   As for playSoundAt().
         * @param volume The gain, as a factor.
         * @param spread As for playSoundAt().
         */
        void playFlatSound(AudioClipHandle clip, float volume = 1.0f, float spread = 0.0f);

        /**
         * @brief Destroy @p target and everything below it, after the hooks have run.
         *
         * @param target The entity to destroy.
         */
        void destroy(EntityId target);

        /**
         * @brief Destroy this behavior's entity and everything below it, after the hooks have run.
         */
        void destroy() { destroy(m_entity); }

        /**
         * @brief Destroy @p target and everything below it after @p seconds.
         *
         * A repeated tick does nothing.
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
         * @brief Put @p target and everything below it somewhere else at once, at rest, and turn its player's look to face the way @p to does.
         *
         * See teleport() in system/physics/teleport.h.
         *
         * @param target The entity to move.
         * @param to     Where to, in world space. Its scale is not used.
         */
        void teleport(EntityId target, const Transform& to);

        /**
         * @brief Put this behavior's entity somewhere else at once.
         *
         * @param to As above.
         */
        void teleport(const Transform& to) { teleport(m_entity, to); }

        /**
         * @brief Push @p target at a point of the world, as a shot, a kick or a blast does.
         *
         * See push() in system/physics/push.h.
         *
         * @param target  The entity to push. With no Dynamic body, nothing happens.
         * @param impulse The push, a force times the time it acts, kg m/s.
         * @param at      Where it pushes, in world space.
         */
        void push(EntityId target, const glm::vec3& impulse, const glm::vec3& at);

        /**
         * @brief Call @p fn once after @p seconds, unless this behavior is destroyed first.
         *
         * A repeated tick does nothing.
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
         * @brief Fade the nearest Animator on this entity or below it to @p clip.
         *
         * A behavior can ask in every tick: a clip that plays goes on, and one that holds stays on its last pose once it has run out (Animator::crossFadeTo).
         *
         * A repeated tick does nothing.
         *
         * @param clip        With none, or one that is no longer loaded, nothing changes.
         * @param fadeSeconds How long the fade takes.
         * @param end         Whether the clip repeats or stays at its last pose.
         * @param lasting     Seconds the clip is to take at the Animator's speed: its pace, up to MAX_PLAY_SPEED. 0 plays it at its own length.
         * @return Whether an Animator took the clip.
         */
        bool playAnimation(
            AnimationClipHandle clip,
            float fadeSeconds = DEFAULT_FADE,
            AnimationEnd end = AnimationEnd::Loop,
            float lasting = 0.0f
        );

        /**
         * @brief Play @p clip once on the nearest Animator on this entity or below it, and as it runs out fade into @p next, which repeats: a hit, then standing up.
         *
         * A behavior can ask in every tick: it goes on, also with @p next, until another clip was asked for in between (Animator::crossFadeThen). To play it again for each press of a key, call `playAnimation(next)` first.
         *
         * A repeated tick does nothing.
         *
         * @param clip        With none, or one that is no longer loaded, nothing changes.
         * @param next        The same.
         * @param fadeSeconds How long each of the two fades takes.
         * @return Whether an Animator took the clips.
         */
        bool playAnimationThen(AnimationClipHandle clip, AnimationClipHandle next, float fadeSeconds = DEFAULT_FADE);

        /**
         * @brief Fade the nearest Animator on this entity or below it to its clip for @p speed in @p stance (Animator::speedClipFor), and repeat that clip at the pace its feet keep up at (Animator::paceFor).
         *
         * A repeated tick does nothing.
         *
         * @param speed       In the unit of the Animator's speed clips, such as CharacterController::measuredSpeed.
         * @param stance      Such as CharacterController::stance.
         * @param fadeSeconds How long the fade takes.
         * @return Whether an Animator took a clip.
         */
        bool playBySpeed(float speed, Stance stance = Stance::Standing, float fadeSeconds = DEFAULT_FADE);

        /**
         * @brief Lay the pose of @p clip's first frame over whatever the nearest Animator on this entity or below it plays, on the bones that the clip turns (Animator::overlay): the arms round a rifle on a body that runs.
         *
         * A repeated tick does nothing.
         *
         * @param clip        Fades in while any other overlay fades out. A null handle fades out all. With one that is no longer loaded, nothing changes.
         * @param fadeSeconds How long a whole fade takes. 0 cuts.
         * @return Whether an Animator took it.
         */
        bool overlayPose(AnimationClipHandle clip, float fadeSeconds = DEFAULT_FADE);

        /**
         * @brief Find the entity called @p name in the whole scene.
         *
         * Of several, the lowest slot. The log warns once a session of a name that is not there.
         *
         * @param name The whole name, as in the Name component.
         * @return The entity, or null.
         */
        EntityId findNamed(std::string_view name) const;

        /**
         * @brief Load another scene in place of the current one.
         *
         * The worlds change at the end of this frame, or, behind a loading screen, of a later one, once the new scene is loaded. The old world plays on unseen until then, and the last call counts, a restartScene() in a later frame too. So a game that restarts a level when its player dies must not do so once the level is won.
         *
         * The game's own pause stays on in the new world (GameClock::setPaused).
         *
         * @param scenePath The scene's file, from the project's root. Nothing happens for an empty path or for a scene that already failed to load from this world, which is logged once.
         */
        void loadScene(const std::string& scenePath);

        /**
         * @brief Start the current scene again, as loadScene() does.
         *
         * If both are called in one frame, loadScene() counts.
         */
        void restartScene();

        /**
         * @brief Leave the game at the end of the frame.
         *
         * In the editor only the play session ends.
         */
        void quit();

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

        /**
         * @brief Call @p fn whenever the player presses Enter in @p field, until this behavior is destroyed.
         *
         * @param field The UITextField's entity.
         * @param fn    Gets what the field holds, a const std::string&.
         */
        template<typename Fn>
        void onSubmit(EntityId field, Fn&& fn) {
            subscribe([field, fn = std::forward<Fn>(fn)](const UISubmitEvent& submit) mutable {
                if (submit.entity == field) fn(submit.text);
            });
        }

        /**
         * @brief Write the words of @p part's UIText.
         *
         * The same words again change nothing (Vkm::Engine::setText).
         */
        void setText(EntityId part, std::string_view text);

        /// Hide @p part and everything below it, or show it again (Vkm::Engine::setHidden).
        void setHidden(EntityId part, bool hidden);

        /// Whether @p part has a Hidden at or above it (Vkm::Engine::isHidden).
        bool isHidden(EntityId part) const;

        /// Show @p menu in place of the menu on top, which closing it shows again (Vkm::Engine::openMenu).
        void openMenu(EntityId menu);

        /// Hide @p menu, and show again the menu that it was opened over (Vkm::Engine::closeMenu).
        void closeMenu(EntityId menu);

        /// The menu on top, or null when none shows (Vkm::Engine::topMenu).
        EntityId topMenu() const;

        /// Give the text field @p field the focus, and take it from the field that had it; null only takes it (Vkm::Engine::focusField).
        void focusField(EntityId field);

    private:
        friend class BehaviorSystem;

        /// A call that after() asked for, and the seconds that are left.
        struct Delayed {
            float                 seconds = 0.0f;
            std::function<void()> fn;
        };

    private:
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
         * @brief Throw the error of a get() that found no component.
         *
         * @param other     What get() was asked of. It may be null or dead.
         * @param component The component's name.
         */
        [[noreturn]] void throwLacking(EntityId other, const char* component) const;

        /**
         * @brief Throw the error of an add() that found the component there already.
         *
         * @param component The component's name.
         */
        [[noreturn]] void throwHaving(const char* component) const;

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
         * @brief Remove every listener from subscribe() and every call from after().
         *
         * BehaviorSystem::fireDestroy() calls this while the event bus still exists.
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

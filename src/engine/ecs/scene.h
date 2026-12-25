#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "vkm_log/assert.h"

#include "base/container/slot_allocator.h"
#include "base/container/sparse_set.h"
#include "base/container/type_registry.h"
#include "base/container/type_values.h"
#include "base/pool_thread.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class EntityCopy;
class Hierarchy;
struct Environment;
struct PhysicsSettings;
struct WorldTransform;

/**
 * @brief Is told when a Scene destroys an entity, but not by clear(), copyFrom() or swap().
 */
class ISceneObserver {
    public:
        ISceneObserver() = default;
        virtual ~ISceneObserver() = default;

        ISceneObserver(const ISceneObserver& other) = delete;
        ISceneObserver& operator=(const ISceneObserver& other) = delete;

        ISceneObserver(ISceneObserver && other) = delete;
        ISceneObserver& operator=(ISceneObserver && other) = delete;

    public:
        /**
         * @brief Called just before @p id is destroyed.
         *
         * @param id Still alive, with all its components.
         */
        virtual void onEntityDestroyed(EntityId id) = 0;
};

/**
 * @brief Holds the entities of a world and their components.
 *
 * Any type that can be copied can be a component, without being registered. Only the frame's thread creates or destroys an entity, and adds or removes a component: on a thread of the pool, that asserts.
 */
class Scene {
    public:
        Scene();
        ~Scene();

        Scene(const Scene& other) = delete;
        Scene& operator=(const Scene& other) = delete;

        Scene(Scene && other) = delete;
        Scene& operator=(Scene && other) = delete;

    public:
        /**
         * @brief Create an entity without components.
         *
         * @return Its id.
         */
        EntityId createEntity() {
            assertOffPool("Scene::createEntity");
            bool recycled = false;
            const EntityId id{m_entityAllocator.allocate(&recycled)};
            // A component whose destructor adds to its own entity leaves that one on the slot.
            if (recycled) {
                m_components.forEach([&](ISparseSet& set) { set.removeIfPresent(id.slot()); });
            }
            return id;
        }

        /**
         * @brief Create an entity in a given slot, which has no components.
         *
         * @param index The slot. One that is taken asserts.
         * @return The entity, or null when the slot is taken, is 0, or is past SlotAllocator::MAX_CLAIMED_INDEX.
         */
        EntityId createEntityAt(uint32_t index) {
            assertOffPool("Scene::createEntityAt");
            const EntityId id{m_entityAllocator.allocateAt(index)};
            if (id) {
                m_components.forEach([&](ISparseSet& set) { set.removeIfPresent(id.slot()); });
            }
            return id;
        }

        /**
         * @brief Destroy an entity and everything below it.
         *
         * @param id The entity. A dead id asserts and changes nothing.
         */
        void destroyEntity(EntityId id);

        /**
         * @brief Destroy an entity and everything below it, and keep their slots for revive().
         *
         * createEntity() uses none of them before clear().
         *
         * @param id The entity. A dead id asserts and changes nothing.
         */
        void shelve(EntityId id);

        /**
         * @brief Keep createEntity() from using a slot below @p floor.
         *
         * createEntityAt() still can.
         */
        void reserveSlotsBelow(uint32_t floor) { m_entityAllocator.reserveBelow(floor); }
        uint32_t slotFloor() const          { return m_entityAllocator.floor(); }
        /**
         * @brief One past the highest slot.
         *
         * Every entity's slot is below this.
         */
        uint32_t slotExtent() const         { return static_cast<uint32_t>(m_entityAllocator.extent()); }

        /**
         * @brief Make a destroyed entity alive again under the same id, without components.
         *
         * @param id An entity that this scene has destroyed.
         * @return False when its slot holds a live entity.
         */
        bool revive(EntityId id) {
            assertOffPool("Scene::revive");
            if (!m_entityAllocator.revive(id.key)) return false;
            m_components.forEach([&](ISparseSet& set) { set.removeIfPresent(id.slot()); });
            return true;
        }

        bool   isAlive(EntityId id) const { return m_entityAllocator.has(id.key); }
        size_t entityCount()        const { return m_entityAllocator.size(); }

        /**
         * @brief The live entity in a slot.
         *
         * @param slot Any value.
         * @return The entity, or null when the slot holds none.
         */
        EntityId liveAt(uint32_t slot) const {
            if (!m_entityAllocator.isAliveAtIndex(slot)) return {};
            return EntityId{m_entityAllocator.handleAt(slot)};
        }

    public:
        /**
         * @brief Add a component to an entity that has none of that type.
         *
         * @tparam T The component's type.
         * @param entity    Must be alive. A dead one asserts and gets nothing.
         * @param component Moved or copied. When the entity has a T already, this asserts, and the first is kept.
         * @return The component in storage. For a dead entity, one that no entity has, valid until the next such add or until the world goes.
         */
        template<typename T>
        auto& add(EntityId entity, T && component) {
            assertOffPool("Scene::add");
            using U = std::remove_cv_t<std::remove_reference_t<T>>;
            if (!VKM_GUARD(isAlive(entity), "Scene::add: entity %u is dead and gets no component", entity.slot())) {
                return state<Spare<U>>().value.emplace(std::forward<T>(component));
            }
            VKM_ASSERT(!has<U>(entity), "Scene::add: entity already carries this component type");
            return getStorage<U>().add(entity.slot(), std::forward<T>(component));
        }

        /**
         * @brief The T of an entity, default-constructed first when it has none.
         *
         * @tparam T Needs a default constructor.
         * @param entity Must be alive.
         * @return The component in storage.
         */
        template<typename T>
        T& getOrAdd(EntityId entity) {
            if (T* held = tryGet<T>(entity)) return *held;
            return add(entity, T{});
        }

        /**
         * @brief Remove the T of an entity, if it has one.
         *
         * @tparam T Not Hierarchy or WorldTransform.
         * @param entity Must be alive. A dead one asserts and loses nothing.
         */
        template<typename T>
        void remove(EntityId entity) {
            static_assert(
                !std::is_same_v<T, Hierarchy> && !std::is_same_v<T, WorldTransform>,
                "an entity leaves the hierarchy through HierarchyOperations::removeFromParent"
            );
            assertOffPool("Scene::remove");
            if (!VKM_GUARD(isAlive(entity), "Scene::remove: entity %u is dead", entity.slot())) return;
            auto* store = findStorage<T>();
            if (store && store->contains(entity.slot())) {
                store->remove(entity.slot());
            }
        }

        /**
         * @brief Whether an entity has a T.
         *
         * @tparam T Any type, also one never added.
         * @param entity Any value. A dead id gives false, without an assert.
         * @return True when it is alive and has a T.
         */
        template<typename T>
        bool has(EntityId entity) const {
            if (!isAlive(entity)) return false;
            auto* store = findStorage<T>();
            return store && store->contains(entity.slot());
        }

        /**
         * @brief The T of an entity that has one.
         *
         * @tparam T The component's type.
         * @param entity Asserts when it is dead or has no T.
         * @return The component. It may move when a T is added or removed on any entity.
         */
        template<typename T>
        T& get(EntityId entity) {
            VKM_ASSERT(isAlive(entity), "Scene::get called with dead/stale entity");
            auto* store = findStorage<T>();
            VKM_ASSERT(store, "Scene::get called for unregistered component type");
            return store->get(entity.slot());
        }

        /// @copydoc get()
        template<typename T>
        const T& get(EntityId entity) const {
            VKM_ASSERT(isAlive(entity), "Scene::get called with dead/stale entity");
            auto* store = findStorage<T>();
            VKM_ASSERT(store, "Scene::get called for unregistered component type");
            return store->get(entity.slot());
        }

        /**
         * @brief The T of an entity, if it has one.
         *
         * @tparam T Any type, also one never added.
         * @param entity Any value.
         * @return The component, or null when the entity is dead or has no T.
         */
        template<typename T>
        T* tryGet(EntityId entity) {
            if (!isAlive(entity)) return nullptr;
            auto* store = findStorage<T>();
            if (!store || !store->contains(entity.slot())) return nullptr;
            return &store->get(entity.slot());
        }

        /// @copydoc tryGet()
        template<typename T>
        const T* tryGet(EntityId entity) const {
            if (!isAlive(entity)) return nullptr;
            const auto* store = findStorage<T>();
            if (!store || !store->contains(entity.slot())) return nullptr;
            return &store->get(entity.slot());
        }

        /**
         * @brief How many entities have a T.
         *
         * @tparam T Any type, also one never added.
         * @return The count.
         */
        template<typename T>
        size_t count() const {
            auto* store = findStorage<T>();
            return store ? store->size() : 0;
        }

    public:
        /**
         * @brief Call @p fn for every entity that has all these types.
         *
         * @tparam First The type whose set is walked, so name the rarest. Do not add or remove one inside, nor destroy an entity that has one.
         * @tparam Rest  The other types an entity must have.
         * @param fn Callable as void(EntityId, First&, Rest&...).
         */
        template<typename First, typename... Rest, typename Fn>
        void forEach(Fn&& fn) { walk<First, Rest...>(*this, fn); }

        /// @copydoc forEach()
        template<typename First, typename... Rest, typename Fn>
        void forEach(Fn&& fn) const { walk<First, Rest...>(*this, fn); }

        /**
         * @brief Call @p fn for every live entity, in the order of the slots.
         *
         * @tparam Fn Takes an EntityId.
         * @param fn Callable as void(EntityId).
         */
        template<typename Fn>
        void forEachEntity(Fn&& fn) const {
            m_entityAllocator.forEach([&](uint32_t idx) {
                fn(liveAt(idx));
            });
        }

    public:
        /**
         * @brief Reset everything but the observers.
         *
         * The sets and the states are destroyed, because their code may be in a gameplay module that is unloaded next.
         */
        void clear();

        /// Free the unused memory of every set.
        void compact() {
            m_components.forEach([](ISparseSet& set) { set.compact(); });
        }

        /**
         * @brief Copy the entities under their own ids, their components and the settings, but not the states.
         *
         * @param other The scene to copy, which must not be this one.
         */
        void copyFrom(const Scene& other);

        /**
         * @brief Copy every component of some entities, except Hierarchy and WorldTransform.
         *
         * @param entities Must be alive. The copy names each by its place here.
         * @return The copy.
         */
        EntityCopy copyEntities(const std::vector<EntityId>& entities) const;

        /**
         * @brief Give entities the components in @p copy.
         *
         * No hierarchy is linked.
         *
         * @param copy     Made by copyEntities(), from any scene.
         * @param entities One for each place of the copy, alive and with none of those components.
         */
        void addCopy(const EntityCopy& copy, const std::vector<EntityId>& entities);

        /**
         * @brief Exchange everything but the observers.
         *
         * @param other The other scene. A pointer from storage<T>() then points into it.
         */
        void swap(Scene& other) noexcept;

        /**
         * @brief Register an observer.
         *
         * @param observer Not owned. Remove it before it is destroyed.
         */
        void addObserver(ISceneObserver* observer) {
            m_observers.push_back(observer);
        }

        /**
         * @brief Remove an observer.
         *
         * @param observer Nothing happens when it is not registered.
         */
        void removeObserver(ISceneObserver* observer) {
            for (auto it = m_observers.begin(); it != m_observers.end(); ++it) {
                if (*it == observer) {
                    m_observers.erase(it);
                    return;
                }
            }
        }

    public:
        /**
         * @brief The set that holds every T.
         *
         * @tparam T Any type, also one never added.
         * @return The set, or null when no entity ever had a T.
         */
        template<typename T>
        SparseSet<T>* storage() { return findStorage<T>(); }

        template<typename T>
        const SparseSet<T>* storage() const { return findStorage<T>(); }

        /**
         * @brief A number that clear(), swap() and copyFrom() change.
         *
         * The next world may use the same ids, so a cache of entities must forget them.
         *
         * @return The current epoch.
         */
        uint64_t epoch() const { return m_epoch; }

        /**
         * @brief The scene's environment.
         *
         * @return The environment, saved with the scene.
         */
        Environment& environment() { return *m_environment; }
        const Environment& environment() const { return *m_environment; }

        /**
         * @brief The scene's physics settings.
         *
         * @return The settings, saved with the scene.
         */
        PhysicsSettings& physics() { return *m_physics; }
        const PhysicsSettings& physics() const { return *m_physics; }

        /**
         * @brief The scene's one T, made on first use and never saved.
         *
         * @tparam T Any type with a default constructor.
         * @return The state. It stays at its address until clear() or copyFrom() destroys it, or swap() gives it to the other scene.
         */
        template<typename T>
        T& state() { return m_states.value<T>(); }

        /// The scene's one T, or null when none was made yet.
        template<typename T>
        const T* findState() const { return m_states.find<T>(); }

    private:
        /// What add() gives for a dead entity, so that its caller has a T to write to.
        template<typename T>
        struct Spare {
            std::optional<T> value;
        };

    private:
        using LetGo = void (SlotAllocator::*)(StorageIndex);  ///< How the slot of a destroyed entity is freed.

        void destroySubtree(EntityId id, LetGo letGo);

        /// Destroy one entity that has no children.
        void destroyLeaf(EntityId id, LetGo letGo);

        /// The type that findStorage<T>() returns for a @p Self.
        template<typename T, typename Self>
        using StorageOf = decltype(std::declval<Self&>().template findStorage<T>());

        /// Does the work of both forEach().
        template<typename First, typename... Rest, typename Self, typename Fn>
        static void walk(Self& self, Fn& fn) {
            auto* const first = self.template findStorage<First>();
            const auto  rest  = std::make_tuple(self.template findStorage<Rest>()...);
            if (!first || !(std::get<StorageOf<Rest, Self>>(rest) && ...)) return;

            [[maybe_unused]] const uint64_t walked = first->structure();
            first->forEach([&](uint32_t slot, auto& component) {
                if (!(std::get<StorageOf<Rest, Self>>(rest)->contains(slot) && ...)) return;
                fn(self.liveAt(slot), component, std::get<StorageOf<Rest, Self>>(rest)->get(slot)...);
                VKM_ASSERT(
                    first->structure() == walked,
                    "Scene::forEach: the type walked was added or removed inside the walk; collect and act after"
                );
            });
        }

        /// The set that holds every T, created on first use.
        template<typename T>
        SparseSet<T>& getStorage() {
            ISparseSet& base = m_components.ensure<T>([] { return std::make_unique<SparseSet<T>>(); });
            return static_cast<SparseSet<T>&>(base);
        }

        /// The set that holds every T, or null when no entity ever had one.
        template<typename T>
        SparseSet<T>* findStorage() {
            return static_cast<SparseSet<T>*>(m_components.find<T>());
        }

        template<typename T>
        const SparseSet<T>* findStorage() const {
            return static_cast<const SparseSet<T>*>(m_components.find<T>());
        }

    private:
        // Never null, made in Scene(), so that the settings' headers stay out of this one.
        std::unique_ptr<Environment>     m_environment;
        std::unique_ptr<PhysicsSettings> m_physics;

        uint64_t m_epoch = 0;

        SlotAllocator                m_entityAllocator;
        TypeRegistry<ISparseSet>     m_components;
        TypeValues                   m_states;
        std::vector<ISceneObserver*> m_observers;  ///< Not owned.
};

/**
 * @brief The fitting entity with the lowest slot.
 *
 * @tparam First The type whose set is walked, so name the rarest.
 * @tparam Rest  The other types the entity must have.
 * @param scene The scene to search.
 * @param pred  Callable as bool(EntityId, const First&, const Rest&...): whether an entity fits.
 * @return The entity, or null when none fits.
 */
template <typename First, typename... Rest, typename Pred>
EntityId findLowestSlot(const Scene& scene, Pred pred) {
    EntityId found{};
    scene.forEach<First, Rest...>([&](EntityId id, const First& first, const Rest&... rest) {
        const bool lower = !found || id.slot() < found.slot();
        if (lower && pred(id, first, rest...)) found = id;
    });
    return found;
}

} // namespace Vkm::Engine

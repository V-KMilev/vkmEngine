#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "base/container/sparse_set.h"
#include "base/container/type_registry.h"

namespace Vkm::Engine {

/**
 * @brief The components of some entities outside any scene, except their Hierarchy and WorldTransform.
 *
 * An entity is named by its place in the list it was copied from.
 */
class EntityCopy {
    public:
        EntityCopy() = default;
        ~EntityCopy() = default;

        EntityCopy(const EntityCopy& other) = delete;
        EntityCopy& operator=(const EntityCopy& other) = delete;

        EntityCopy(EntityCopy && other) noexcept : m_count(other.m_count) {
            m_components.swap(other.m_components);
            other.m_count = 0;
        }
        EntityCopy& operator=(EntityCopy && other) noexcept {
            m_components.swap(other.m_components);
            std::swap(m_count, other.m_count);
            return *this;
        }

    public:
        /// How many entities the copy holds.
        size_t size() const { return m_count; }

        /// The bytes of its sets, without this object's own.
        size_t heapBytes() const {
            size_t bytes = 0;
            m_components.forEach([&](const ISparseSet& set) { bytes += set.bytes(); });
            return bytes;
        }

        /**
         * @brief The T of one entity.
         *
         * @tparam T The component's type.
         * @param place The entity's place in the copy.
         * @return The component, or null when the entity has none.
         */
        template<typename T>
        T* tryGet(size_t place) {
            auto* set = static_cast<SparseSet<T>*>(m_components.find<T>());
            return set && set->contains(keyOf(place)) ? &set->get(keyOf(place)) : nullptr;
        }

        /// @copydoc tryGet()
        template<typename T>
        const T* tryGet(size_t place) const {
            const auto* set = static_cast<const SparseSet<T>*>(m_components.find<T>());
            return set && set->contains(keyOf(place)) ? &set->get(keyOf(place)) : nullptr;
        }

        /**
         * @brief Remove the T of one entity, if it has one.
         *
         * @tparam T The component's type.
         * @param place The entity's place in the copy.
         */
        template<typename T>
        void remove(size_t place) {
            if (ISparseSet* set = m_components.find<T>()) set->removeIfPresent(keyOf(place));
        }

        /**
         * @brief Call @p fn with each T in the copy.
         *
         * @tparam T  The component's type.
         * @tparam Fn Takes size_t and T&.
         * @param fn Callable as void(size_t place, T&).
         */
        template<typename T, typename Fn>
        void forEach(Fn&& fn) {
            auto* set = static_cast<SparseSet<T>*>(m_components.find<T>());
            if (!set) return;
            set->forEach([&](uint32_t key, T& component) { fn(static_cast<size_t>(key - 1), component); });
        }

    private:
        friend class Scene;

        /// One more than the place, because SparseSet has no key 0.
        static uint32_t keyOf(size_t place) { return static_cast<uint32_t>(place + 1); }

    private:
        TypeRegistry<ISparseSet> m_components;  ///< Keyed by keyOf().
        size_t                   m_count = 0;
};

} // namespace Vkm::Engine

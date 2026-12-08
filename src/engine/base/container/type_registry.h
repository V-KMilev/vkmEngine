#pragma once

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "base/container/type_id.h"

namespace Vkm::Engine {

/**
 * @brief One object per type, made on first use.
 *
 * @tparam Base A polymorphic base, or a struct that is the same for every type.
 */
template <typename Base>
class TypeRegistry {
    public:
        TypeRegistry()  = default;
        ~TypeRegistry() = default;

        TypeRegistry(const TypeRegistry& other) = delete;
        TypeRegistry& operator=(const TypeRegistry& other) = delete;

        TypeRegistry(TypeRegistry && other) = delete;
        TypeRegistry& operator=(TypeRegistry && other) = delete;

    public:
        /**
         * @brief The object for T, made on the first call.
         *
         * @tparam T    The type that names the object.
         * @tparam Make Takes nothing.
         * @param make Callable returning a std::unique_ptr<Base>.
         * @return The object. It keeps its address until it is destroyed, also through swap().
         */
        template <typename T, typename Make>
        Base& ensure(Make&& make) {
            const TypeId id = typeId<T>();
            if (id >= m_slots.size()) m_slots.resize(id + 1);
            std::unique_ptr<Base>& held = m_slots[id];
            if (!held) held = make();
            return *held;
        }

        /**
         * @brief The object for T, if there is one.
         *
         * @tparam T The type that names the object.
         * @return The object, or null.
         */
        template <typename T>
        Base* find() {
            const TypeId id = typeId<T>();
            return id < m_slots.size() ? m_slots[id].get() : nullptr;
        }

        /// @copydoc find()
        template <typename T>
        const Base* find() const {
            const TypeId id = typeId<T>();
            return id < m_slots.size() ? m_slots[id].get() : nullptr;
        }

        /// Destroy every object.
        void clear() { m_slots.clear(); }

        /**
         * @brief Destroy every object that @p pred accepts.
         *
         * @tparam Pred Takes const Base&, returns bool.
         * @param pred Callable as bool(const Base&).
         */
        template <typename Pred>
        void removeIf(Pred&& pred) {
            for (auto& held : m_slots) {
                if (held && pred(static_cast<const Base&>(*held))) held.reset();
            }
        }

        /**
         * @brief Replace everything here with copies of what another registry holds.
         *
         * @tparam Copy Takes const Base&.
         * @param other Must not be this registry.
         * @param copy  Callable as std::unique_ptr<Base>(const Base&).
         */
        template <typename Copy>
        void copyFrom(const TypeRegistry& other, Copy&& copy) {
            m_slots.clear();
            m_slots.resize(other.m_slots.size());
            for (size_t id = 0; id < other.m_slots.size(); ++id) {
                if (other.m_slots[id]) m_slots[id] = copy(static_cast<const Base&>(*other.m_slots[id]));
            }
        }

        /**
         * @brief Call @p fn with each object here and the slot of the same type in another registry.
         *
         * @tparam Fn Takes const Base& and std::unique_ptr<Base>&.
         * @param into The other registry, whose slot may be null.
         * @param fn   Callable as void(const Base&, std::unique_ptr<Base>&).
         */
        template <typename Fn>
        void forEachWith(TypeRegistry& into, Fn&& fn) const {
            if (into.m_slots.size() < m_slots.size()) into.m_slots.resize(m_slots.size());
            for (size_t id = 0; id < m_slots.size(); ++id) {
                if (m_slots[id]) fn(static_cast<const Base&>(*m_slots[id]), into.m_slots[id]);
            }
        }

        /**
         * @brief Exchange everything with another registry.
         *
         * @param other The registry to exchange with.
         */
        void swap(TypeRegistry& other) noexcept { m_slots.swap(other.m_slots); }

        /**
         * @brief Call @p fn for every object.
         *
         * @tparam Fn Takes Base&.
         * @param fn Callable as void(Base&).
         */
        template <typename Fn>
        void forEach(Fn&& fn) {
            for (auto& held : m_slots) {
                if (held) fn(*held);
            }
        }

        /// @copydoc forEach()
        template <typename Fn>
        void forEach(Fn&& fn) const {
            for (const auto& held : m_slots) {
                if (held) fn(*held);
            }
        }

    private:
        std::vector<std::unique_ptr<Base>> m_slots;
};

} // namespace Vkm::Engine

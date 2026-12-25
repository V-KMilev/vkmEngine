#pragma once

#include <cstdint>
#include <type_traits>

#include "ecs/entity.h"

namespace Vkm::Engine {

template<typename Signature>
class EntityMapping;

/**
 * @brief Translates between entities and the numbers that a file, a prefab or a connection uses for them.
 *
 * It only points to the function that it wraps. None maps to none, without a call.
 *
 * @tparam R The type of the result.
 * @tparam A The type of the argument. Zero or a null EntityId means none.
 */
template<typename R, typename A>
class EntityMapping<R(A)> {
    public:
        /**
         * @brief Wrap the function @p fn.
         *
         * Without the condition, Fn& would match a mapping better than the copy constructor does.
         *
         * @tparam Fn Callable as R(A).
         * @param fn Must live longer than the mapping.
         */
        template<typename Fn, typename = std::enable_if_t<!std::is_same_v<std::decay_t<Fn>, EntityMapping>>>
        EntityMapping(Fn& fn) noexcept
            : m_carrier(&fn)
            , m_call([](void* c, A from) -> R { return (*static_cast<Fn*>(c))(from); })
        {}
        ~EntityMapping() = default;

        EntityMapping(const EntityMapping& other) = default;
        EntityMapping& operator=(const EntityMapping& other) = default;

        EntityMapping(EntityMapping && other) = default;
        EntityMapping& operator=(EntityMapping && other) = default;

        /**
         * @brief Translate one reference.
         *
         * @param from The entity or the number.
         * @return The result, or none when @p from is none or unknown.
         */
        R operator()(A from) const {
            return from ? m_call(m_carrier, from) : R{};
        }

    private:
        void* m_carrier = nullptr;
        R (*m_call)(void*, A) = nullptr;
};

/// From a file's number to the entity, for a load.
using EntityResolver = EntityMapping<EntityId(uint32_t)>;

/// From an entity to a file's number, for a save.
using EntityNamer = EntityMapping<uint32_t(EntityId)>;

} // namespace Vkm::Engine

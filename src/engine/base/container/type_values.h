#pragma once

#include <memory>

#include "base/container/type_registry.h"

namespace Vkm::Engine {

/**
 * @brief One value of each type, made on first use.
 */
class TypeValues {
    public:
        TypeValues()  = default;
        ~TypeValues() = default;

        TypeValues(const TypeValues& other) = delete;
        TypeValues& operator=(const TypeValues& other) = delete;

        TypeValues(TypeValues && other) = delete;
        TypeValues& operator=(TypeValues && other) = delete;

    public:
        /**
         * @brief The one T, made on first use.
         *
         * @tparam T Any type with a default constructor.
         * @return The value. It stays at its address until clear() destroys it, also through swap().
         */
        template<typename T>
        T& value() {
            Erased& held = m_values.ensure<T>([] { return std::make_unique<Held<T>>(); });
            return static_cast<Held<T>&>(held).value;
        }

        /// The one T, or null when none was made yet.
        template<typename T>
        const T* find() const {
            const auto* held = static_cast<const Held<T>*>(m_values.find<T>());
            return held ? &held->value : nullptr;
        }

        /// Destroy every value.
        void clear() { m_values.clear(); }

        /// Exchange every value with @p other.
        void swap(TypeValues& other) noexcept { m_values.swap(other.m_values); }

    private:
        /// A value without its type.
        class Erased {
            public:
                Erased() = default;
                virtual ~Erased() = default;

                Erased(const Erased& other) = delete;
                Erased& operator=(const Erased& other) = delete;

                Erased(Erased && other) = delete;
                Erased& operator=(Erased && other) = delete;
        };

        /// A value of type T.
        template<typename T>
        struct Held final : Erased {
            T value{};
        };

    private:
        TypeRegistry<Erased> m_values;
};

} // namespace Vkm::Engine

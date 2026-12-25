#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>

namespace Vkm::Engine::Reflect {

namespace Detail {
    /// Converts to a field of any type.
    struct AnyField {
        template<typename T>
        operator T() const;
    };

    /// Whether T can be initialized from as many AnyFields as there are numbers in Indices.
    template<typename T, typename Indices, typename = void>
    inline constexpr bool BRACED = false;

    template<typename T, size_t... I>
    inline constexpr bool BRACED<T, std::index_sequence<I...>, std::void_t<decltype(
        T{(void(I), AnyField{})...}
    )>> = true;

    /// The most AnyFields that T can be initialized from, counting up from @p N.
    template<typename T, size_t N = 0>
    constexpr size_t bracedFrom() {
        static_assert(std::is_aggregate_v<T>, "a field count is an aggregate's");
        if constexpr (BRACED<T, std::make_index_sequence<N + 1>>) return bracedFrom<T, N + 1>();
        else return N;
    }
}

/**
 * @brief How many fields the aggregate T has.
 *
 * A field that is a C array counts as many times as it has elements.
 */
template<typename T>
inline constexpr size_t FIELD_COUNT = Detail::bracedFrom<T>();

} // namespace Vkm::Engine::Reflect

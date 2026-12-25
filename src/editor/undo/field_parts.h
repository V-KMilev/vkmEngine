#pragma once

#include <bitset>
#include <cstddef>
#include <tuple>
#include <type_traits>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Some of the parts of a reflected struct, such as those that an edit changed.
 *
 * The parts are each number of a vector, each part of a reflected struct that a field holds, and any other field as a whole. They are counted in the order of the fields.
 */
using FieldParts = std::bitset<128>;

/**
 * @brief What of an edit the rest of the selection gets.
 */
struct SharedParts {
    FieldParts given;   ///< The parts whose value they get.
    FieldParts turned;  ///< The rotations that they turn by as much, so that each keeps its own.

    bool any() const { return given.any() || turned.any(); }
};

/// How many numbers a glm vector holds, and 0 for any other type.
template <typename V>
inline constexpr std::size_t VECTOR_NUMBERS = 0;

template <glm::length_t N, typename E, glm::qualifier Q>
inline constexpr std::size_t VECTOR_NUMBERS<glm::vec<N, E, Q>> = N;

/// How many parts a value of type V has (FieldParts).
template <typename V>
constexpr std::size_t partCount();

/// How many parts the value of a field has.
template <typename T, typename V>
constexpr std::size_t partCount(const Reflect::Field<T, V>&) { return partCount<V>(); }

template <typename V>
constexpr std::size_t partCount() {
    if constexpr (VECTOR_NUMBERS<V> != 0) {
        return VECTOR_NUMBERS<V>;
    } else if constexpr (Reflect::IS_REFLECTED<V>) {
        const auto sum = [](const auto&... field) { return (std::size_t{0} + ... + partCount(field)); };
        return std::apply(sum, Reflect::Traits<V>::fields());
    } else {
        return 1;
    }
}

/**
 * @brief Call @p fn for each part of some values of one type.
 *
 * @param first The index of their first part.
 * @param fn    Callable taking the index of a part, and what each value holds there.
 * @param value A value, const or not.
 * @param more  The other values.
 */
template <typename Fn, typename A, typename... V>
void forEachPart(std::size_t first, const Fn& fn, A& value, const V&... more) {
    using Value = std::remove_const_t<A>;
    static_assert((std::is_same_v<V, Value> && ...), "values of one type");
    if constexpr (VECTOR_NUMBERS<Value> != 0) {
        for (glm::length_t i = 0; i < value.length(); ++i) fn(first++, value[i], more[i]...);
    } else if constexpr (Reflect::IS_REFLECTED<Value>) {
        const auto each = [&](const auto& field) {
            forEachPart(first, fn, value.*(field.ptr), more.*(field.ptr)...);
            first += partCount(field);
        };
        std::apply([&](const auto&... field) { (each(field), ...); }, Reflect::Traits<Value>::fields());
    } else {
        fn(first, value, more...);
    }
}

} // namespace Vkm::Engine

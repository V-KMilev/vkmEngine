#pragma once

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "base/reflect/field_info.h"

namespace Vkm::Engine::Reflect {

/**
 * @brief Always false, but known only once T is, so a static_assert at the end of an `if constexpr` chain fails only for a type that no branch takes.
 *
 * @tparam T The type that the chain tests.
 */
template<typename T>
inline constexpr bool DEPENDENT_FALSE = false;

/// Whether @p name ends in "color", in any case, so that a vector of that name is edited as one.
constexpr bool namesAColor(std::string_view name) {
    constexpr std::string_view COLOR = "color";
    if (name.size() < COLOR.size()) return false;
    const std::string_view tail = name.substr(name.size() - COLOR.size());
    return (tail[0] == 'c' || tail[0] == 'C') && tail.substr(1) == COLOR.substr(1);
}

/**
 * @brief One reflected field: its name, the pointer to the member, and what the inspector shows for it.
 */
template<typename T, typename M>
struct Field {
    std::string_view name;
    M T::*           ptr;
    float            min = 0.0f;     ///< The editor keeps an edit of the field, dragged or typed, between min and max, and so does clampToRanges(). When the two are equal, there are no limits.
    float            max = 0.0f;
    const char*      tip = nullptr;  ///< The text that explains the field, shown as its tooltip.
    bool             color = namesAColor(name);  ///< Three or four numbers that are edited as a color.
};

/// Lets `Field{"position", &Transform::position}` work out T and M.
template<typename T, typename M>
Field(const char*, M T::*, float = 0.0f, float = 0.0f, const char* = nullptr) -> Field<T, M>;

/// What the inspector shows for @p field.
template<typename T, typename M>
constexpr FieldInfo infoOf(const Field<T, M>& field) {
    // From a string literal in VKM_F, so data() ends with a zero.
    return {field.name.data(), field.tip, field.min, field.max, field.color};
}

template<typename M>             inline constexpr bool HOLDS_COLORS                    = std::is_same_v<M, glm::vec3> || std::is_same_v<M, glm::vec4>;
template<typename E, typename A> inline constexpr bool HOLDS_COLORS<std::vector<E, A>> = HOLDS_COLORS<E>;

/// The Field of a VKM_F_COLOR row.
template<typename T, typename M>
constexpr Field<T, M> colorRow(const char* name, M T::* ptr, const char* tip) {
    static_assert(HOLDS_COLORS<M>, "VKM_F_COLOR is for a glm::vec3, a glm::vec4 or a list of them");
    return {name, ptr, 0.0f, 0.0f, tip, true};
}

/**
 * @brief The first argument of a reflect block's list of fields, so that each VKM_F can start with a comma.
 */
struct FieldsBegin {};

/**
 * @brief All fields of a reflect block as one tuple.
 */
template<typename... Fields>
constexpr std::tuple<Fields...> fieldTuple(FieldsBegin, Fields... fields) {
    return std::tuple<Fields...>(fields...);
}

/**
 * @brief What is known about a reflected type: NAME, its name without its namespace, and fields(), a tuple of Field.
 *
 * VKM_REFLECT_BEGIN specializes it.
 */
template<typename T>
struct Traits;

/**
 * @brief Call @p fn for every reflected field of an object, in the order of the reflect block.
 *
 * @tparam T  A reflected type, const or not.
 * @tparam Fn Takes the name and the field.
 * @param obj When it is const, @p fn gets const references.
 * @param fn  Callable taking (std::string_view name, field reference).
 */
template<typename T, typename Fn>
constexpr void forEachField(T& obj, Fn&& fn) {
    using Bare = std::remove_const_t<T>;
    constexpr auto tup = Traits<Bare>::fields();
    const auto visit   = [&](auto&&... f) { ((fn(f.name, obj.*(f.ptr))), ...); };
    std::apply(visit, tup);
}

/**
 * @brief A type's name without its namespace.
 *
 * @param qualified The name as written, with its namespace.
 * @return A pointer into @p qualified.
 */
constexpr const char* shortName(const char* qualified) {
    const char* last = qualified;
    for (const char* p = qualified; *p; ++p) {
        if (p[0] == ':' && p[1] == ':') last = p + 2;
    }
    return last;
}

/**
 * @brief Whether T is a reflected type.
 *
 * Asking does not build its list of fields.
 */
template<typename T, typename = void>
inline constexpr bool IS_REFLECTED = false;

template<typename T>
inline constexpr bool IS_REFLECTED<T, std::void_t<decltype(Traits<T>::NAME)>> = true;

/**
 * @brief Whether T's reflect block has a `static void fieldsRead(T&)`, which ReflectJson::loadFields calls once it has read T's fields from a file.
 */
template<typename T, typename = void>
inline constexpr bool HAS_FIELDS_READ = false;

template<typename T>
inline constexpr bool HAS_FIELDS_READ<T, std::void_t<decltype(
    Traits<T>::fieldsRead(std::declval<T&>())
)>> = true;

/// Whether T is a std::vector.
template<typename T>             struct IsVector                    : std::false_type {};
template<typename E, typename A> struct IsVector<std::vector<E, A>> : std::true_type  {};

/// Whether T is a std::map keyed by text.
template<typename T>                         struct IsTextMap                                 : std::false_type {};
template<typename V, typename C, typename A> struct IsTextMap<std::map<std::string, V, C, A>> : std::true_type  {};

/// Whether T is a std::optional.
template<typename T> struct IsOptional                   : std::false_type {};
template<typename V> struct IsOptional<std::optional<V>> : std::true_type  {};

/// Whether @p a and @p b hold the same value: every reflected field of a struct and every item of a list, at any depth.
template<typename V>
bool same(const V& a, const V& b) {
    if constexpr (IS_REFLECTED<V>) {
        const auto all = [&](const auto&... field) { return (same(a.*(field.ptr), b.*(field.ptr)) && ...); };
        return std::apply(all, Traits<V>::fields());
    } else if constexpr (IsVector<V>::value || std::is_array_v<V>) {
        const auto each = [](const auto& x, const auto& y) { return same(x, y); };
        return std::equal(std::begin(a), std::end(a), std::begin(b), std::end(b), each);
    } else {
        return a == b;
    }
}

/// Copy every reflected field of @p from into @p into, whose other fields stay as they are.
template<typename T>
void copyFields(T& into, const T& from) {
    const auto copyOne = [](auto& to, const auto& value) {
        if constexpr (std::is_array_v<std::remove_reference_t<decltype(to)>>) std::copy(std::begin(value), std::end(value), std::begin(to));
        else                                                                  to = value;
    };
    const auto copy = [&](const auto&... field) { (copyOne(into.*(field.ptr), from.*(field.ptr)), ...); };
    std::apply(copy, Traits<T>::fields());
}

/// Whether T is a vector or a matrix of glm, which has a length of its own.
template<typename T, typename = void>
inline constexpr bool IS_MATH_VECTOR = false;

template<typename T>
inline constexpr bool IS_MATH_VECTOR<T, std::void_t<decltype(T::length())>> = true;

template<typename T>
void clampToRanges(T& value);

/// Bring every number of one field, @p member, between @p lo and @p hi, unless these are equal, and a struct in it into its own ranges.
template<typename M>
void clampField(M& member, float lo, float hi) {
    if constexpr (IS_REFLECTED<M>) {
        clampToRanges(member);
    } else if constexpr (IsVector<M>::value) {
        for (auto& element : member) clampField(element, lo, hi);
    } else if constexpr (IS_MATH_VECTOR<M>) {
        for (int i = 0; i < M::length(); ++i) clampField(member[i], lo, hi);
    } else if constexpr (std::is_arithmetic_v<M> && !std::is_same_v<M, bool>) {
        if (lo < hi) member = static_cast<M>(std::clamp(static_cast<float>(member), lo, hi));
    }
}

/// Bring every number that @p value holds between its field's min and max, at any depth of structs and lists.
template<typename T>
void clampToRanges(T& value) {
    const auto all = [&](const auto&... field) { (clampField(value.*(field.ptr), field.min, field.max), ...); };
    std::apply(all, Traits<T>::fields());
}

/// Do as clampToRanges() with those fields of @p value alone that differ from @p was, so what was past its range before stays so.
template<typename T>
void clampChanges(T& value, const T& was) {
    const auto clampOne = [](auto& member, const auto& before, float lo, float hi) {
        if constexpr (IS_REFLECTED<std::decay_t<decltype(member)>>) clampChanges(member, before);
        else if (!same(member, before))                             clampField(member, lo, hi);
    };
    const auto all = [&](const auto&... field) { (clampOne(value.*(field.ptr), was.*(field.ptr), field.min, field.max), ...); };
    std::apply(all, Traits<T>::fields());
}

} // namespace Vkm::Engine::Reflect

/**
 * @brief Start the reflect block of a type.
 *
 * Use it at global scope, with the type's full name. A field without a row is not saved.
 *
 *   VKM_REFLECT_BEGIN(::Vkm::Engine::Transform)
 *       VKM_F(position)
 *   VKM_REFLECT_END()
 *
 * Each row is VKM_F(name), VKM_F(name, "tip") or VKM_F(name, min, max, "tip"). VKM_F_COLOR(name) and VKM_F_COLOR(name, "tip") are for a color whose name does not end in "color": a glm::vec3, a glm::vec4 or a list of them. No commas go between the rows.
 */
#define VKM_REFLECT_BEGIN(Type) VKM_REFLECT_TRAITS(Type, )

/// VKM_REFLECT_BEGIN with @p Members declared beside NAME in the Traits.
#define VKM_REFLECT_TRAITS(Type, Members) VKM_REFLECT_SPECIALIZE(template<>, Type, Type, Members)

/// VKM_REFLECT_TRAITS for a class template with one type parameter, which @p Members and the fields call `T`.
#define VKM_REFLECT_TEMPLATE(Template, Members) \
    VKM_REFLECT_SPECIALIZE(template<typename T>, Template, Template<T>, Members)

/**
 * @brief Open the Traits of @p Type, with the name @p Name, declared under @p Head.
 *
 * The list of fields follows.
 */
#define VKM_REFLECT_SPECIALIZE(Head, Name, Type, Members)                              \
    namespace Vkm::Engine::Reflect {                                                   \
    Head struct Traits<Type> {                                                         \
        static constexpr const char* NAME = ::Vkm::Engine::Reflect::shortName(#Name); \
        Members                                                                        \
        template<typename VkmReflected = Type>                                         \
        static constexpr auto fields() {                                               \
            return ::Vkm::Engine::Reflect::fieldTuple(::Vkm::Engine::Reflect::FieldsBegin{}

#define VKM_F(...) \
    VKM_F_PICK(__VA_ARGS__, VKM_F_RANGE, VKM_F_RANGE_WANTS_A_TIP, VKM_F_TIP, VKM_F_NAME, )(__VA_ARGS__)
#define VKM_F_PICK(a, b, c, d, chosen, ...) chosen
#define VKM_F_NAME(name) VKM_F_RANGE(name, 0.0f, 0.0f, nullptr)
#define VKM_F_TIP(name, tip) VKM_F_RANGE(name, 0.0f, 0.0f, tip)
#define VKM_F_RANGE(name, min, max, tip) \
    , ::Vkm::Engine::Reflect::Field{#name, &VkmReflected::name, min, max, tip}

#define VKM_F_COLOR(...) VKM_F_COLOR_PICK(__VA_ARGS__, VKM_F_COLOR_TIP, VKM_F_COLOR_NAME, )(__VA_ARGS__)
#define VKM_F_COLOR_PICK(a, b, chosen, ...) chosen
#define VKM_F_COLOR_NAME(name) VKM_F_COLOR_TIP(name, nullptr)
#define VKM_F_COLOR_TIP(name, tip) \
    , ::Vkm::Engine::Reflect::colorRow(#name, &VkmReflected::name, tip)

#define VKM_REFLECT_END()                                                              \
            );                                                                         \
        }                                                                              \
    };                                                                                 \
    }

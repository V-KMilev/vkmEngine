#pragma once

#include <string_view>
#include <tuple>
#include <type_traits>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/// Whether T is an EntityId.
template <typename T> struct IsEntityId : std::is_same<T, EntityId> {};

/**
 * @brief Finds what a component refers to in its reflected fields: an asset (AssetRef) or an entity (EntityId), also inside lists and nested structs.
 */
namespace References {

    template <template <typename> class Is, typename V>
    constexpr bool contains();

    /// The type of the member that a Reflect::Field points to.
    template <typename Field>
    struct MemberOf;

    template <typename T, typename M>
    struct MemberOf<Reflect::Field<T, M>> { using Type = M; };

    /// Whether one of the fields holds a value whose type Is accepts.
    template <template <typename> class Is, typename Fields>
    struct AnyFieldContains;

    template <template <typename> class Is, typename... Fields>
    struct AnyFieldContains<Is, std::tuple<Fields...>>
        : std::bool_constant<(contains<Is, typename MemberOf<Fields>::Type>() || ...)> {};

    /**
     * @brief Whether a V is, or holds at any depth, a value whose type Is accepts.
     *
     * @tparam Is A trait such as IsAssetRef or IsEntityId.
     * @tparam V Any type.
     */
    template <template <typename> class Is, typename V>
    constexpr bool contains() {
        if constexpr (Is<V>::value) {
            return true;
        } else if constexpr (Reflect::IsVector<V>::value) {
            return contains<Is, typename V::value_type>();
        } else if constexpr (Reflect::IS_REFLECTED<V>) {
            return AnyFieldContains<Is, decltype(Reflect::Traits<V>::fields())>::value;
        } else {
            return false;
        }
    }

    /**
     * @brief Call @p fn with each value that contains() finds.
     *
     * @tparam Is A trait such as IsAssetRef or IsEntityId.
     * @param value Searched at any depth. When it is const, @p fn gets const values.
     * @param fn    Called for a null reference too.
     */
    template <template <typename> class Is, typename V, typename Fn>
    void forEach(V& value, Fn&& fn) {
        using Bare = std::remove_const_t<V>;
        if constexpr (Is<Bare>::value) {
            fn(value);
        } else if constexpr (Reflect::IsVector<Bare>::value) {
            if constexpr (contains<Is, typename Bare::value_type>()) {
                for (auto& element : value) forEach<Is>(element, fn);
            }
        } else if constexpr (Reflect::IS_REFLECTED<Bare>) {
            if constexpr (contains<Is, Bare>()) {
                Reflect::forEachField(value, [&](std::string_view, auto& field) { forEach<Is>(field, fn); });
            }
        }
    }

} // namespace References

/// Whether T has a field that can name an asset.
template <typename T>
inline constexpr bool NAMES_ASSETS = References::contains<IsAssetRef, T>();

/// Whether T has a field that can name an entity.
template <typename T>
inline constexpr bool NAMES_ENTITIES = References::contains<IsEntityId, T>();

} // namespace Vkm::Engine

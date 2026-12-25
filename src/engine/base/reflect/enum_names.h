#pragma once

#include <cstddef>
#include <string_view>
#include <type_traits>

namespace Vkm::Engine::Reflect {

/**
 * @brief The names of an enum's values.
 *
 * VKM_ENUM_NAMES specializes this for an enum.
 */
template<typename Enum>
struct EnumNames;

/**
 * @brief The name of an enum value, as a file stores it and the editor shows it.
 *
 * @tparam Enum Registered with VKM_ENUM_NAMES.
 * @param value The value.
 * @return Its name, or the first name when @p value is out of range.
 */
template<typename Enum>
constexpr const char* enumName(Enum value) {
    using Names = EnumNames<Enum>;
    const auto index = static_cast<std::size_t>(value);
    return index < Names::count ? Names::values[index] : Names::values[0];
}

/**
 * @brief Find the enum value with a given name.
 *
 * @tparam Enum Registered with VKM_ENUM_NAMES.
 * @param name     The name, as a file stores it.
 * @param[out] out Keeps what it held when no value has the name.
 * @return True when a value has the name.
 */
template<typename Enum>
bool enumFromNameChecked(std::string_view name, Enum& out) {
    using Names = EnumNames<Enum>;
    for (std::size_t i = 0; i < Names::count; ++i) {
        if (name == Names::values[i]) {
            out = static_cast<Enum>(i);
            return true;
        }
    }
    return false;
}

/**
 * @brief Whether Enum is registered with VKM_ENUM_NAMES.
 */
template<typename Enum, typename = void>
inline constexpr bool HAS_ENUM_NAMES = false;

template<typename Enum>
inline constexpr bool HAS_ENUM_NAMES<Enum, std::void_t<decltype(EnumNames<Enum>::count)>> = true;

} // namespace Vkm::Engine::Reflect

/**
 * @brief Give the values of an enum their names, in the order of the values.
 *
 * Use it at global scope, for an enum that ends with `Count`.
 *
 *   VKM_ENUM_NAMES(::Vkm::Engine::LightType, "Directional", "Point", "Spot")
 */
#define VKM_ENUM_NAMES(EnumType, ...)                                            \
    namespace Vkm::Engine::Reflect {                                             \
    template<> struct EnumNames<EnumType> {                                      \
        static constexpr const char* const values[] = { __VA_ARGS__ };           \
        static constexpr std::size_t count = sizeof(values) / sizeof(values[0]); \
        static_assert(                                                           \
            count == static_cast<std::size_t>(EnumType::Count),                  \
            #EnumType " names out of sync with its Count sentinel"               \
        );                                                                       \
    };                                                                           \
    }

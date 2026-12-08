#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

#include <nlohmann/json.hpp>

namespace Vkm::Engine {

// Converting a number to a type that cannot hold it is undefined, and a file can hold any number, so every read checks first.

/**
 * @brief Whether @p j is a number that a T can hold.
 *
 * An integer T drops the fraction first.
 */
template<typename T>
bool fitsIn(const nlohmann::json& j) {
    using Limits = std::numeric_limits<T>;
    if (!j.is_number()) return false;
    if constexpr (!Limits::is_integer) {
        const double value = j.get<double>();
        return value >= -static_cast<double>(Limits::max()) && value <= static_cast<double>(Limits::max());
    } else {
        if (j.is_number_unsigned()) return j.get<uint64_t>() <= static_cast<uint64_t>(Limits::max());
        if (j.is_number_integer()) {
            const int64_t value = j.get<int64_t>();
            if constexpr (Limits::is_signed) {
                return value >= static_cast<int64_t>(Limits::lowest())
                    && value <= static_cast<int64_t>(Limits::max());
            } else {
                return value >= 0 && static_cast<uint64_t>(value) <= static_cast<uint64_t>(Limits::max());
            }
        }
        const double above = std::ldexp(1.0, Limits::digits);  // max + 1, which a double holds exactly.
        const double value = j.get<double>();
        return value < above && (Limits::is_signed ? value >= -above : value > -1.0);
    }
}

/**
 * @brief Return @p j as a T.
 *
 * Throws when it is not a number, or one that a T cannot hold.
 */
template<typename T>
T jsonToNumber(const nlohmann::json& j) {
    if (!j.is_number()) {
        const std::string held = j.type_name();
        throw nlohmann::json::type_error::create(302, "type must be number, but is " + held, &j);
    }
    if (!fitsIn<T>(j)) throw nlohmann::json::out_of_range::create(406, "number out of its field's range", &j);
    return j.get<T>();
}

/**
 * @brief The number at @p key, or @p fallback when the key is absent.
 *
 * Throws as jsonToNumber() does.
 */
template<typename T>
T numberAt(const nlohmann::json& j, const char* key, T fallback) {
    const auto it = j.find(key);
    return it == j.end() ? fallback : jsonToNumber<T>(*it);
}

} // namespace Vkm::Engine

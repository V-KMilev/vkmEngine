#pragma once

#include <string>

namespace Vkm::Engine {

/**
 * @brief The name asked for, or the first free one of "wanted (2)", "wanted (3)" and so on.
 *
 * @param wanted  The name asked for.
 * @param isTaken Callable as bool(const std::string&).
 * @return A name not in use.
 */
template <typename IsTaken>
std::string firstFreeName(const std::string& wanted, const IsTaken& isTaken) {
    if (!isTaken(wanted)) return wanted;
    for (int n = 2;; ++n) {
        std::string candidate = wanted + " (" + std::to_string(n) + ")";
        if (!isTaken(candidate)) return candidate;
    }
}

} // namespace Vkm::Engine

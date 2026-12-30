#pragma once

#include <algorithm>
#include <cctype>
#include <string_view>

namespace Vkm::Engine {

/**
 * @brief Whether @p text contains @p filter, ignoring case.
 *
 * @param text   The text to search in.
 * @param filter An empty one is found in everything.
 * @return Whether it was found.
 */
inline bool matchesFilter(std::string_view text, std::string_view filter) {
    const auto same = [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    };
    return filter.empty()
        || std::search(text.begin(), text.end(), filter.begin(), filter.end(), same) != text.end();
}

} // namespace Vkm::Engine

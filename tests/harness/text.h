#pragma once

// What the tests ask of a text.

#include <string>

namespace Vkm::Test {

/// How many times @p part occurs in @p text.
inline int countIn(const std::string& text, const std::string& part) {
    int    count = 0;
    size_t at    = text.find(part);
    while (at != std::string::npos) {
        ++count;
        at = text.find(part, at + part.size());
    }
    return count;
}

} // namespace Vkm::Test

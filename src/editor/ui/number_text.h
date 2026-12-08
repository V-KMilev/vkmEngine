#pragma once

#include <cstdint>

namespace Vkm::Engine {

/// What groupedNumber writes.
struct NumberText {
    char buf[28] = {};
};

/// Write @p n with commas between its thousands, such as "2,464".
NumberText groupedNumber(uint64_t n);

/// What countText writes.
struct CountText {
    char buf[60] = {};
};

/// Write how much of @p total is @p done, such as "943 / 1,591".
CountText countText(uint64_t done, uint64_t total);

} // namespace Vkm::Engine

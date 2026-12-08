#include "ui/number_text.h"

#include <cstdio>

namespace Vkm::Engine {

NumberText groupedNumber(uint64_t n) {
    char digits[24];
    const int count = std::snprintf(digits, sizeof(digits), "%llu", static_cast<unsigned long long>(n));
    NumberText text;
    int at = 0;
    for (int i = 0; i < count; ++i) {
        if (i > 0 && (count - i) % 3 == 0) text.buf[at++] = ',';
        text.buf[at++] = digits[i];
    }
    return text;
}

CountText countText(uint64_t done, uint64_t total) {
    CountText text;
    std::snprintf(text.buf, sizeof(text.buf), "%s / %s", groupedNumber(done).buf, groupedNumber(total).buf);
    return text;
}

} // namespace Vkm::Engine

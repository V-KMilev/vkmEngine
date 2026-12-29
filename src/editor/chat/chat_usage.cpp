#include "chat/chat_usage.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace Vkm::Engine {

float leftOf(double used, double whole) {
    return static_cast<float>(std::clamp(1.0 - used / whole, 0.0, 1.0));
}

std::string moneyOf(double amount, const std::string& currency) {
    if (amount <= 0.0) return {};
    char number[32];
    std::snprintf(number, sizeof(number), "%.2f", amount);
    return currency == "USD" ? "$" + std::string(number) : number + (" " + currency);
}

int64_t momentOf(const std::string& text) {
    std::tm utc{};
    std::string rest;
    std::istringstream in(text);
    in >> std::get_time(&utc, "%Y-%m-%dT%H:%M:%S") >> rest;
    // Before the Z there may be parts of a second.
    if (rest.empty() || rest.back() != 'Z') return 0;
#if defined(_WIN32)
    return _mkgmtime(&utc);
#else
    return timegm(&utc);
#endif
}

} // namespace Vkm::Engine

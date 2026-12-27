#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Vkm::Engine {

/// A limit that the person's account sets for the agent, such as that of a week.
struct ChatLimit {
    std::string name;
    float       left   = 1.0f;  ///< Of it, from 0 to 1.
    int64_t     resets = 0;     ///< When it is whole again, in Unix seconds. 0 when the agent does not say.
};

/// What is left to an agent, as far as it says.
struct ChatUsage {
    std::optional<float>   memory;  ///< Of what it can keep in mind of the conversation, from 0 to 1.
    std::vector<ChatLimit> limits;
    std::string            cost;    ///< Of the conversation so far, such as "$0.42".
};

/// The share of @p whole that is left once @p used is gone, from 0 to 1.
float leftOf(double used, double whole);

/// An amount of money as a person reads it, or empty for nothing.
std::string moneyOf(double amount, const std::string& currency);

/// The moment that @p text names as "2026-10-06T18:00:00Z" does, in Unix seconds, or 0 for any other text.
int64_t momentOf(const std::string& text);

} // namespace Vkm::Engine

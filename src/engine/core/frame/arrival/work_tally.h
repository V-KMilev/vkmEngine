#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief Work counted as it is done, where what is left can grow as well as shrink.
 *
 * What is done never goes back.
 */
struct WorkTally {
    uint32_t seen = 0;  ///< Every unit seen left to do since the count began.
    uint32_t left = 0;  ///< As last counted.

    /// Set what is left now; what it grew by joins what was seen.
    void setLeft(uint32_t now) {
        if (now > left) seen += now - left;
        left = now;
    }

    uint32_t done() const { return seen - left; }
};

} // namespace Vkm::Engine

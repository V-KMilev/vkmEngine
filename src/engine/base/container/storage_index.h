#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief A handle: the index of a slot, and the slot's generation when the handle was issued.
 */
struct StorageIndex {
    uint32_t index      = 0;  ///< 0 means null.
    uint32_t generation = 0;

    constexpr explicit operator bool() const noexcept { return index != 0; }

    /**
     * @brief Whether two handles are the same one.
     *
     * @param other The handle to compare with.
     * @return True when both index and generation are equal.
     */
    constexpr bool operator==(const StorageIndex& other) const noexcept {
        return index == other.index && generation == other.generation;
    }
    constexpr bool operator!=(const StorageIndex& other) const noexcept {
        return !(*this == other);
    }
};

static_assert(sizeof(StorageIndex) == 8, "StorageIndex must be 8 bytes");

} // namespace Vkm::Engine

#pragma once

#include "base/container/storage_index.h"

namespace Vkm::Engine {

/**
 * @brief Names an asset: a slot index and the slot's generation.
 *
 * One made by default names nothing, and an old one no longer matches when its slot is used again.
 *
 * @tparam ResourceType The asset type, such as MeshAsset.
 */
template <typename ResourceType>
struct Handle {
    using Asset = ResourceType;
    StorageIndex key = {};

    /**
     * @brief True when the handle was given a slot.
     *
     * The asset may have been removed since (ResourceManager::isAlive).
     */
    constexpr explicit operator bool() const noexcept { return bool(key); }

    constexpr bool operator==(const Handle& other) const noexcept { return key == other.key; }

    constexpr bool operator!=(const Handle& other) const noexcept { return key != other.key; }

    /**
     * @brief The slot's index, for sorting, for a log line or for a table with a row for each slot.
     *
     * It does not name the asset: another one takes the slot when this one is gone. What is kept from one frame to the next compares the whole handle.
     */
    constexpr uint32_t id() const noexcept { return key.index; }
};

} // namespace Vkm::Engine

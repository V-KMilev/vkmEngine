#pragma once

#include <cstdint>

#include "base/container/storage_index.h"

namespace Vkm::Engine {

/**
 * @brief The id of an entity in one Scene.
 *
 * When the slot is used again, the old id does not name the new entity.
 */
struct EntityId {
    StorageIndex key = {};

    /**
     * @brief False for the null id only.
     *
     * Scene::isAlive says whether the entity is alive.
     */
    constexpr explicit operator bool() const noexcept { return bool(key); }

    constexpr bool operator==(const EntityId& other) const noexcept {
        return key == other.key;
    }
    constexpr bool operator!=(const EntityId& other) const noexcept {
        return key != other.key;
    }

    constexpr uint32_t slot() const noexcept { return key.index; }

    constexpr uint32_t generation() const noexcept { return key.generation; }
};

static_assert(sizeof(EntityId) == 8, "EntityId must be 8 bytes");

} // namespace Vkm::Engine

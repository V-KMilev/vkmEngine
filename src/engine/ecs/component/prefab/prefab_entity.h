#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief The number that names an entity inside a prefab.
 *
 * The prefab file gives it once and never uses it again, so an override still finds its entity after an edit.
 */
struct PrefabEntity {
    static constexpr uint32_t ROOT = 0;

    uint32_t uid = ROOT;
};

} // namespace Vkm::Engine

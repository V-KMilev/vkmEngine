#pragma once

#include <cstdint>
#include <string>

#include "base/reflect/reflect.h"
#include "ecs/component/scene/transform.h"
#include "ecs/prefab_instances.h"

namespace Vkm::Engine {

/**
 * @brief Tells clients which prefab the server built at this entity after the scene loaded.
 *
 * NetSession::instantiateShared adds it, and a client removes it once it has built the same.
 */
struct NetSpawn {
    std::string prefab;  ///< Relative to the project.
    Transform   at;      ///< Where it was built.

    Prefab::BuiltSlots slots;  ///< The slot that the server gave each entity below this one. Empty when there are more than NET_SPAWN_MAX_SLOTS.

    uint32_t fingerprint = 0;  ///< Of the server's copy of the file (Prefab::fingerprint).
};

} // namespace Vkm::Engine

// No fields, because a codec of its own sends it (net/wire/codecs.h). The block gives it its name on the network.
VKM_REFLECT_BEGIN(::Vkm::Engine::NetSpawn)
VKM_REFLECT_END()

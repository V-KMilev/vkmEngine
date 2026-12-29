#pragma once

#include <cstdint>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Counts how often an entity without a Rigidbody was put somewhere else at once, so that every end draws that as a cut.
 *
 * A body counts its own (Rigidbody::teleports). It is added at the first jump, by teleport() or by an Animation that starts, or starts again from another place.
 */
struct NetJumps {
    uint8_t count = 0;  ///< Counting round.
};

} // namespace Vkm::Engine

// No fields, because a codec of its own sends it (net/wire/codecs.h). The block gives it its name on the network.
VKM_REFLECT_BEGIN(::Vkm::Engine::NetJumps)
VKM_REFLECT_END()

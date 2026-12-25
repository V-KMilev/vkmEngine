#pragma once

#include "vkm_log/assert.h"

namespace Vkm::Engine {

/**
 * @brief Whether the calling thread is one of the pool's.
 *
 * It has a header of its own because the pool's would bring <future> into every file that knows a Scene.
 *
 * @return False on a thread that a game started itself too.
 */
bool onPoolThread();

/**
 * @brief Assert that a call which belongs to the frame's thread is not made on a thread of the pool.
 *
 * @param call Its name, for the log.
 */
inline void assertOffPool(const char* call) {
    VKM_ASSERT(!onPoolThread(), "%s on a thread of the pool: collect what to do, and do it on the frame's thread", call);
}

} // namespace Vkm::Engine

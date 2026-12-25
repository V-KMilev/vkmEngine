#include "base/pool_thread.h"

#include "vkm_platform/threading/thread_pool.h"

namespace Vkm::Engine {

bool onPoolThread() {
    return Platform::isWorkerThread();
}

} // namespace Vkm::Engine

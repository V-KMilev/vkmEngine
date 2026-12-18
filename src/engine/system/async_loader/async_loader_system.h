#pragma once

#include "core/system.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;

/**
 * @brief Finalizes completed loads until nothing in @p resources is still loading. A tool's or a test's wait, never a frame's: the calling thread runs queued pool work meanwhile.
 *
 * Completions for another manager's assets go back on the queue.
 *
 * @param resources Holds the assets waited on.
 * @return False when an asset came out empty (logged), or when the process was asked to stop with loads left.
 */
bool awaitAsyncLoads(ResourceManager& resources);

/**
 * @brief Finalizes the asset loads that the AsyncLoadQueue has completed, once a frame.
 */
class AsyncLoaderSystem : public System {
    public:
        AsyncLoaderSystem() = default;
        ~AsyncLoaderSystem() override = default;

        AsyncLoaderSystem(const AsyncLoaderSystem& other) = delete;
        AsyncLoaderSystem& operator=(const AsyncLoaderSystem& other) = delete;

        AsyncLoaderSystem(AsyncLoaderSystem && other) = delete;
        AsyncLoaderSystem& operator=(AsyncLoaderSystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;
};

} // namespace Vkm::Engine

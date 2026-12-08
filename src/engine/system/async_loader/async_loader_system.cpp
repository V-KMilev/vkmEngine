#define VKM_LOG_CATEGORY "ASYNC_LOADER"

#include "system/async_loader/async_loader_system.h"

#include <chrono>
#include <cstdint>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"
#include "vkm_platform/process/this_process.h"
#include "vkm_platform/threading/thread_pool.h"

#include "debug/error/engine_error_log.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "resource/asset/texture_asset.h"
#include "resource/async_load_queue.h"

namespace Vkm::Engine {

namespace {

std::unordered_set<uint64_t> inFlight(const ResourceManager& resources) {
    std::unordered_set<uint64_t> pending;
    resources.forEachOfType<MeshAsset>([&](MeshHandle, const MeshAsset& mesh) {
        if (mesh.loading) pending.insert(mesh.uid());
    });
    resources.forEachOfType<TextureAsset>([&](TextureHandle, const TextureAsset& tex) {
        if (tex.loading) pending.insert(tex.uid());
    });
    return pending;
}

template <typename Completion>
std::vector<Completion> ownOnly(
    std::vector<Completion> drained,
    const std::unordered_set<uint64_t>& pending,
    void (AsyncLoadQueue::*putBack)(Completion)
) {
    std::vector<Completion> own;
    for (Completion& c : drained) {
        if (pending.count(c.assetUid) > 0) own.push_back(std::move(c));
        else (AsyncLoadQueue::get().*putBack)(std::move(c));
    }
    return own;
}

// Checked alive first, as rm.edit on a destroyed asset reads a freed slot. The uid names the target, not the handle: a replacement graph reuses handles (ResourceManager::epoch).
template <typename Asset>
size_t finalize(ResourceManager& rm, std::vector<LoadCompletion<Asset>> completions) {
    size_t failed = 0;
    for (LoadCompletion<Asset>& c : completions) {
        if (!c.handle) continue;
        if (!rm.isAlive(c.handle)) {
            LOG_DEBUG("Async handle %u dead before completion landed - dropping", c.handle.id());
            continue;
        }

        Asset& live = rm.edit(c.handle);
        if (live.uid() != c.assetUid) {
            LOG_DEBUG(
                "Async completion for a replaced asset (slot %u, now '%s') - dropping",
                c.handle.id(),
                live.name().c_str()
            );
            continue;
        }

        // An error, not a warning: the reports are how a cook learns that an asset came out empty.
        if (!hasContent(c.decoded)) {
            const bool first = live.loading && !hasContent(live);
            reportError(
                "Asset",
                live.name(),
                first ? "its file could not be read - it is left empty"
                      : "its file could not be read again - it is left as it was"
            );
            if (std::exchange(live.loading, false)) rm.commit(c.handle);
            if (first) {
                rm.markRead(c.handle);
                ++failed;
            }
            continue;
        }
        c.decoded.loading = false;
        if (rm.swapValue(c.handle, c.decoded)) rm.markRead(c.handle);
    }
    return failed;
}

} // namespace

bool awaitAsyncLoads(ResourceManager& resources) {
    AsyncLoadQueue& queue  = AsyncLoadQueue::get();
    size_t          failed = 0;
    for (bool first = true; !Platform::stopRequested(); first = false) {
        const std::unordered_set<uint64_t> pending = inFlight(resources);
        if (pending.empty()) return failed == 0;
        if (first) LOG_INFO("Waiting for %zu asset(s) to load", pending.size());
        failed += finalize(resources, ownOnly(queue.drainTextures(), pending, &AsyncLoadQueue::pushTexture));
        failed += finalize(resources, ownOnly(queue.drainMeshes(), pending, &AsyncLoadQueue::pushMesh));
        if (inFlight(resources).empty()) return failed == 0;
        if (!Platform::runQueued()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

void AsyncLoaderSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("AsyncLoaderSystem");
    AsyncLoadQueue& queue = AsyncLoadQueue::get();
    finalize(ctx.resources, queue.drainTextures());
    finalize(ctx.resources, queue.drainMeshes());
}

} // namespace Vkm::Engine

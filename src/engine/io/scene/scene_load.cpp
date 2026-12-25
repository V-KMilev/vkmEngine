#define VKM_LOG_CATEGORY "IO"

#include "io/scene/scene_load.h"

#include <condition_variable>
#include <exception>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "io/asset/asset_loader.h"
#include "io/asset/byte_stream.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "io/scene/scene_fingerprint.h"
#include "io/scene/scene_serializer.h"
#include "io/scene/scene_names.h"
#include "resource/asset_set.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

struct SceneLoad::State {
    explicit State(const Loader& load) : loader(load), assets(load.resources()) {}

    std::string path;    ///< Absolute.
    Loader      loader;

    std::mutex              mutex;
    std::condition_variable ended;
    bool                    claimed = false;  ///< The work off the frame has begun, on a worker or in finish().
    bool                    done    = false;  ///< The work off the frame has ended.
    bool                    worker  = false;  ///< The work off the frame ran on a worker, and not on the frame's thread.

    bool           parsed      = false;  ///< The file was read and parsed into doc, and its prefabs and assets were looked up.
    nlohmann::json doc;
    uint64_t       fingerprint = 0;
    WorldAssets    assets;

    std::unique_ptr<SceneSerializer::SceneBuild> build;  ///< Null until it has begun.
    std::optional<bool>                          came;   ///< What SceneLoad::build() returned. None until it was called.
};

namespace {

struct Spent {
    TakenAssets    assets;  ///< Of the old world, and not used by the new one.
    nlohmann::json doc;
};

bool readBytes(const std::string& path, std::string& bytes) {
    std::ifstream in(path, std::ios::binary);
    return in && readRest(in, bytes);
}

} // namespace

void SceneLoad::readOffFrame(State& load) {
    std::string bytes;
    if (!readBytes(load.path, bytes)) {
        LOG_ERROR("Scene: cannot open '%s'", load.path.c_str());
        return;
    }
    load.doc         = parseJson(bytes);
    load.fingerprint = fingerprintWorld(bytes, SceneSerializer::prefabsOf(load.doc));
    load.assets.prefetch(SceneSerializer::assetNames(load.doc));
    load.parsed = true;
}

void SceneLoad::runOrWait(State& load) {
    std::unique_lock<std::mutex> lock(load.mutex);
    if (!load.claimed) {
        load.claimed = true;
        load.worker  = Platform::isWorkerThread();
        lock.unlock();
        // The load ends whatever throws, or the world would wait for it for ever.
        try {
            readOffFrame(load);
        } catch (const std::exception& e) {
            LOG_ERROR("Scene: '%s' could not be read: %s", load.path.c_str(), e.what());
        } catch (...) {
            LOG_ERROR("Scene: '%s' could not be read", load.path.c_str());
        }
        lock.lock();
        load.done = true;
        load.ended.notify_all();
        return;
    }
    load.ended.wait(lock, [&] { return load.done; });
}

SceneLoad::SceneLoad(const std::string& path, const Loader& loader)
    : m_state(std::make_shared<State>(loader))
{
    m_state->path = Roots::resolveProjectPath(path).string();
    Platform::addTask([state = m_state]() { runOrWait(*state); });
}

SceneLoad::~SceneLoad() {
    // Destroyed on this thread, because the destructors of its behaviors are the game's code. The task can keep the state longer.
    m_state->build.reset();
    // The task then finds the load ended and reads nothing.
    const std::lock_guard<std::mutex> lock(m_state->mutex);
    if (!m_state->claimed) {
        m_state->claimed = true;
        m_state->done    = true;
    }
}

bool SceneLoad::ready() const {
    const std::lock_guard<std::mutex> lock(m_state->mutex);
    return m_state->done;
}

SceneSerializer::SceneBuild& SceneLoad::building(State& load) {
    if (!load.build) {
        const Loader world = load.loader.building(load.assets);
        load.build = std::make_unique<SceneSerializer::SceneBuild>(load.doc, world, load.path);
    }
    return *load.build;
}

bool SceneLoad::built() const {
    VKM_ASSERT(ready(), "a load is asked whether it is built before its reads are done");
    const State& load = *m_state;
    // When the file could not be read there is nothing to build, and build() returns false.
    return !load.parsed || (load.build && load.build->done());
}

void SceneLoad::step() {
    runOrWait(*m_state);
    State& load = *m_state;
    if (load.parsed) building(load).step();
}

bool SceneLoad::build() {
    State& load = *m_state;
    if (load.came) return *load.came;
    runOrWait(load);
    load.came = load.parsed && building(load).build();
    if (load.parsed && !*load.came) {
        // A read that is still running for one of these finds no asset when it ends, and its result is dropped.
        const AssetSet& added = load.assets.added();
        load.loader.resources().dropWorldAssets(
            [&](AssetType type, StorageIndex key) { return added.has(type, key); }
        );
    }
    return *load.came;
}

bool SceneLoad::finish(Scene& scene, const AssetSet* retained) {
    State& load = *m_state;
    if (!build()) return false;
    load.assets.completeUsed(load.loader);
    if (!building(load).finish(scene)) return false;

    const AssetSet& used = load.assets.used();
    const auto unused = [&](AssetType type, StorageIndex key) {
        return !used.has(type, key) && !(retained && retained->has(type, key));
    };
    // Freed on the pool only when a worker read the file: a block goes back to the heap of the thread that allocated it (docs/io/inside.md).
    auto spent = std::make_unique<Spent>();
    spent->assets = load.loader.resources().dropWorldAssets(unused);
    spent->doc    = std::move(load.doc);
    if (load.worker) Platform::addTask([spent = std::move(spent)]() mutable { spent.reset(); });
    return true;
}

uint64_t SceneLoad::fingerprint() const {
    const std::lock_guard<std::mutex> lock(m_state->mutex);
    return m_state->done ? m_state->fingerprint : 0;
}

const std::string& SceneLoad::path() const { return m_state->path; }

} // namespace Vkm::Engine

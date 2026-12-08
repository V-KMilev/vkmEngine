// Plays a project without a window and checks the hash of its bodies and joints.
//
//     vkm_physics_hash <project> <ticks> <steps a frame> <workers> <hash>
//
// Each frame runs <steps a frame> ticks, so a world that does something per frame ends with another hash. The pool has <workers> workers, none with 0, where every loop runs on its caller in order, or as many as a game has with "default", and the hash must not depend on it. Exits with 0 when the hash at tick <ticks> is <hash>, and with 1 when it is not.

#define VKM_LOG_CATEGORY "HASH"

#include <algorithm>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "base/fnv1a.h"
#include "core/clock.h"
#include "engine.h"
#include "core/frame/arrival/asset_loads.h"
#include "core/frame_context.h"
#include "core/system.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "host.h"
#include "host_boot.h"

using namespace Vkm::Engine;

namespace {

// From the lowest slot, so that the hash does not depend on the order of the storage.
template <typename T>
std::vector<uint32_t> keysOf(Scene& scene) {
    std::vector<uint32_t> keys;
    if (auto* held = scene.storage<T>()) {
        for (uint32_t i = 0; i < held->size(); ++i) keys.push_back(held->keyAt(i));
    }
    std::sort(keys.begin(), keys.end());
    return keys;
}

uint64_t hashOf(Scene& scene) {
    uint64_t hash = FNV1A_OFFSET_BASIS;
    const auto add = [&](const auto& value) { hash = fnv1a64Bytes(&value, sizeof(value), hash); };
    for (const uint32_t key : keysOf<Rigidbody>(scene)) {
        const EntityId   id   = scene.liveAt(key);
        const Rigidbody& body = scene.get<Rigidbody>(id);
        add(key);
        add(id.generation());
        if (const Transform* pose = scene.tryGet<Transform>(id)) {
            add(pose->position);
            add(pose->rotation);
        }
        add(body.linearVelocity);
        add(body.angularVelocity);
        add(body.sleeping);
        add(body.sleepTimer);
        add(static_cast<bool>(body.supportBody));
        add(body.supportNormal);
        add(body.blockNormal);
        add(body.supportBody.slot());
    }
    for (const uint32_t key : keysOf<Joint>(scene)) {
        const Joint& joint = scene.get<Joint>(scene.liveAt(key));
        add(key);
        add(joint.resolvedDistance);
        add(joint.heldRotation);
        add(joint.heldResolved);
    }
    return hash;
}

class Hasher : public System {
    public:
        Hasher(int ticks, int steps, uint64_t expected)
            : m_ticks(ticks)
            , m_steps(steps)
            , m_expected(expected)
        {}
        ~Hasher() override = default;

        Hasher(const Hasher& other) = delete;
        Hasher& operator=(const Hasher& other) = delete;

        Hasher(Hasher && other) = delete;
        Hasher& operator=(Hasher && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            ++m_frame;
            if (!m_started) {
                // The recorded run started from a complete world.
                if (ctx.clock.isWorldWaiting() || assetsLoading(ctx.resources) > 0) return;
                m_started    = true;
                m_startFrame = m_frame;
                m_startTick  = ctx.clock.tick();
            }

            const int tick = static_cast<int>(ctx.clock.tick() - m_startTick);
            if (tick >= m_ticks) {
                const uint64_t hash = hashOf(ctx.scene);
                m_matched = tick == m_ticks && hash == m_expected;
                std::printf(
                    "tick %d hash %016" PRIx64 ", recorded %016" PRIx64 "\n",
                    tick,
                    hash,
                    m_expected
                );
                ctx.ending = true;
                return;
            }
            if ((m_frame - m_startFrame) % m_steps == 0) ctx.clock.requestStep(m_steps);
        }

        bool matched() const { return m_matched; }

    private:
        int      m_ticks      = 0;
        int      m_steps      = 1;
        uint64_t m_expected   = 0;
        int      m_frame      = 0;
        int      m_startFrame = 0;
        uint32_t m_startTick  = 0;
        bool     m_started    = false;
        bool     m_matched    = false;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 6) {
        std::printf("Usage: %s <project> <ticks> <steps a frame> <workers> <hash>\n", argv[0]);
        return 2;
    }
    const int ticks = std::atoi(argv[2]);
    const int steps = std::max(1, std::atoi(argv[3]));
    const std::string workers = argv[4];
    const uint64_t expected = std::strtoull(argv[5], nullptr, 16);
    if (workers != "default") {
        char* end = nullptr;
        const long count = std::strtol(workers.c_str(), &end, 10);
        if (end == workers.c_str() || *end != '\0' || count < 0) {
            std::printf("workers is a count, 0 for none, or default\n");
            return 2;
        }
        Vkm::Platform::startPool(static_cast<size_t>(count));
    }

    Vkm::App::HostRole hashing;
    hashing.plays = Vkm::App::PlayedWorld{"hash", "hashing"};
    return Vkm::App::runHost(2, argv, hashing, [&](Vkm::App::Host& host) {
        if (!host.start() || !host.playWorld()) return EXIT_FAILURE;
        Hasher& hasher = host.engine().addSystem<Hasher>(SystemStage::Editor, ticks, steps, expected);
        host.engine().clock().setPaused(true);
        host.run();
        return hasher.matched() ? EXIT_SUCCESS : EXIT_FAILURE;
    });
}

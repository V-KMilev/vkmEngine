// The gameplay module that the tests load. It is built twice, with VKM_FIXTURE_BUILD 1 and 2, so a test can see a reload run the new code.

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <thread>

#include "system/script/behavior_api.h"

#include "net/wire/schema.h"
#include "vkm_platform/threading/thread_pool.h"

namespace Fixture {

using namespace Vkm::Engine;

// The module's own event type, so the code of its event bus is in the module.
struct Beat {
    int count = 1;
};

class Counter : public Behavior<Counter> {
    public:
        void onStart() override {
            ++starts;
            build = VKM_FIXTURE_BUILD;
            subscribe([this](const Beat& beat) { beats += beat.count; });
        }

        void onFixedUpdate(float dt) override {
            events().enqueue(Beat{});
            if (!isSimulated()) return;
            if (Transform* at = tryGet<Transform>()) at->position.x += speed * dt;
        }

    public:
        float       speed  = 1.0f;
        std::string label;
        int         starts = 0;
        int         build  = 0;
        int         beats  = 0;
};

class Searcher : public Behavior<Searcher> {
    public:
        void onStart() override { Vkm::Platform::addBatch(m_batch, 1); }

        void onDestroy() override {
            m_going = true;
            Vkm::Platform::waitForBatch(m_batch);
        }

    private:
        void search() {
            while (!m_going) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            LOG_WARNING("The search ended");
        }

    private:
        std::atomic<bool>           m_going{false};
        std::function<void(size_t)> m_search = [this](size_t) { search(); };
        Vkm::Platform::Batch        m_batch{m_search};
};

class Straggler : public Behavior<Straggler> {
    public:
        void onStart() override {
            Vkm::Platform::addTask([running = m_running] {
                *running = true;
                while (Vkm::Platform::workerCount() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                LOG_WARNING("The straggler ended");
            });
        }

        void onUpdate(float) override {
            if (*m_running) quit();
        }

    private:
        std::shared_ptr<std::atomic<bool>> m_running = std::make_shared<std::atomic<bool>>(false);
};

struct Health {
    float points = 100.0f;
};

} // namespace Fixture

namespace {

[[maybe_unused]] const bool g_loaded = [] {
    if (const char* gate = std::getenv("VKM_FIXTURE_LOAD_GATE")) {
        while (!std::filesystem::exists(gate)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (const char* seconds = std::getenv("VKM_FIXTURE_LOAD_SECONDS")) {
        std::this_thread::sleep_for(std::chrono::duration<double>(std::atof(seconds)));
    }
    return true;
}();  ///< Takes VKM_FIXTURE_LOAD_SECONDS to load, or until the file VKM_FIXTURE_LOAD_GATE is there, so that a test can look at a host while it boots.

} // namespace

VKM_BEHAVIOR(::Fixture::Counter)
    VKM_F(speed)
    VKM_F(label)
    VKM_F(starts)
    VKM_F(build, "Which build last started it")
    VKM_F(beats)
VKM_REFLECT_END()

VKM_BEHAVIOR(::Fixture::Searcher)
VKM_REFLECT_END()

VKM_BEHAVIOR(::Fixture::Straggler)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Fixture::Health)
    VKM_F(points)
VKM_REFLECT_END()

VKM_GAME_MODULE()

VKM_MODULE_ENTRY
void vkmSetupNetwork(Vkm::Engine::GamePlayers& players) {
    using namespace Vkm::Engine;

    NetSchema::replicate<Fixture::Health>();
    players.onSpawn(
        [](Scene& scene, ResourceManager&, PlayerId id) {
            const EntityId player = scene.createEntity();
            Transform at;
            at.position = {3.0f * static_cast<float>(id), 0.0f, 0.0f};
            scene.add(player, at);
            scene.add(player, Fixture::Health{});
            return player;
        },
        [](Scene& scene, ResourceManager&, PlayerId, EntityId player) { scene.destroyEntity(player); }
    );
}

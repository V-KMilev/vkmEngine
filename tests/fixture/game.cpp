// The gameplay module that the tests load. It is built twice, with VKM_FIXTURE_BUILD 1 and 2, so a test can see a reload run the new code.

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "system/script/behavior_api.h"

#include "ecs/component/scene/transform.h"
#include "net/wire/schema.h"
#include "resource/resource_manager.h"
#include "vkm_platform/threading/thread_pool.h"

namespace Fixture {

using namespace Vkm::Engine;

// The module's own event type, so the code of its event bus is in the module.
struct Beat {
    int count = 1;
};

// The second build has dropped a value.
#if VKM_FIXTURE_BUILD == 1
enum class Gait { Walk, Run, Crawl, Count };
#else
enum class Gait { Walk, Run, Count };
#endif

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
        float                    speed  = 1.0f;
        std::string              label;
        std::vector<std::string> marks;
        Gait                     gait   = Gait::Walk;
        int                      starts = 0;
        int                      build  = 0;
        int                      beats  = 0;
};

// The second build has dropped this behavior.
#if VKM_FIXTURE_BUILD == 1
class Retired : public Behavior<Retired> {
    public:
        void onStart() override { ++starts; }

    public:
        float pension = 0.0f;
        int   starts  = 0;
};
#endif

class Searcher : public Behavior<Searcher> {
    public:
        void onStart() override { Vkm::Platform::addBatch(m_batch, 1); }

        // The batch itself waits for the search as the behavior goes.
        void onDestroy() override { m_going = true; }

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

// What a Keeper carries. It says so as it goes, from the module's code, so a test sees that it went while the module was loaded.
class Keepsake {
    public:
        Keepsake() = default;
        ~Keepsake() {
            if (m_kept) LOG_WARNING("The keepsake went");
        }

        Keepsake(const Keepsake& other) = delete;
        Keepsake& operator=(const Keepsake& other) = delete;

        Keepsake(Keepsake && other) = delete;
        Keepsake& operator=(Keepsake && other) = delete;

    public:
        void keep() { m_kept = true; }

    private:
        bool m_kept = false;
};

class Keeper : public Behavior<Keeper> {
    public:
        void onStart() override { carried<Keepsake>().keep(); }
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

#if VKM_FIXTURE_BUILD == 1
VKM_ENUM_NAMES(::Fixture::Gait, "Walk", "Run", "Crawl")
#else
VKM_ENUM_NAMES(::Fixture::Gait, "Walk", "Run")
#endif

VKM_BEHAVIOR(::Fixture::Counter)
    VKM_F(speed)
    VKM_F(label)
    VKM_F(marks)
    VKM_F(gait)
    VKM_F(starts)
    VKM_F(build, "Which build last started it")
    VKM_F(beats)
VKM_REFLECT_END()

#if VKM_FIXTURE_BUILD == 1
VKM_BEHAVIOR(::Fixture::Retired)
    VKM_F(pension)
    VKM_F(starts)
VKM_REFLECT_END()
#endif

VKM_BEHAVIOR(::Fixture::Searcher)
VKM_REFLECT_END()

VKM_BEHAVIOR(::Fixture::Straggler)
VKM_REFLECT_END()

VKM_BEHAVIOR(::Fixture::Keeper)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Fixture::Health)
    VKM_F(points)
VKM_REFLECT_END()

VKM_GAME_MODULE()

VKM_MODULE_ENTRY
void vkmSetupNetwork(Vkm::Engine::GamePlayers& players) {
    using namespace Vkm::Engine;

    NetSchema::replicate<Fixture::Health>();
    players.onSpawn([](Scene& scene, ResourceManager&, PlayerId id) {
        const EntityId player = scene.createEntity();
        Transform at;
        at.position = {3.0f * static_cast<float>(id), 0.0f, 0.0f};
        scene.add(player, at);
        scene.add(player, Fixture::Health{});
        return player;
    });
}

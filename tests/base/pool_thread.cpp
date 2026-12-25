// The calls that belong to the frame's thread, made on a worker of the pool.

#include <atomic>
#include <cstddef>
#include <functional>
#include <string>

#include "vkm_log/assert.h"

#include "vkm_platform/threading/thread_pool.h"

#include "base/event/event_bus.h"
#include "ecs/scene.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace PoolThread {

struct Health {
    int hp = 100;
};

struct Shield {};

struct Ping {};

// Makes a call in the body of a parallel loop, on a worker.
void onWorker(const std::function<void()>& call) {
    std::atomic<bool> claimed{false};
    Vkm::Platform::parallelFor(2, 1, [&](size_t i) {
        if (i == 0) {
            // The caller's own piece, which leaves the other to a worker.
            WAIT_FOR(claimed);
            return;
        }
        claimed = true;
        call();
    });
}

// Whether a child that runs the body stops at the assert that names the call.
bool stopsNaming(const char* call, const std::function<void()>& body) {
    const std::string words = std::string(call) + " on a thread of the pool";
    const int before = countInLog(words);
    return inChild(body) == Ended::Stopped && countInLog(words) == before + 1;
}

class LoopDestroyer : public Behavior<LoopDestroyer> {
    public:
        void onFixedUpdate(float) override {
            onWorker([&] {
                if (later) destroyAfter(1.0f);
                else       destroy();
            });
        }

    public:
        bool later = false;
};

} // namespace PoolThread

VKM_BEHAVIOR(::PoolThread::LoopDestroyer)
VKM_REFLECT_END()

using namespace PoolThread;

TEST("a worker that changes the scene, uses the event bus or destroys through a behavior stops at an assert that names the call") {
    // Only a build with asserts stops at this mistake.
    if (!Vkm::Log::ASSERTS) skip("asserts do not run in this build");
    const auto stops = [](const char* call, const std::function<void()>& made) {
        return stopsNaming(call, [&] { onWorker(made); });
    };

    Scene scene;
    const EntityId knight = scene.createEntity();
    const EntityId gone   = scene.createEntity();
    scene.add(knight, Health{});
    scene.destroyEntity(gone);
    CHECK(stops("Scene::createEntity", [&] { scene.createEntity(); }));
    CHECK(stops("Scene::createEntityAt", [&] { scene.createEntityAt(gone.slot()); }));
    CHECK(stops("Scene::revive", [&] { scene.revive(gone); }));
    CHECK(stops("Scene::destroyEntity", [&] { scene.destroyEntity(knight); }));
    CHECK(stops("Scene::shelve", [&] { scene.shelve(knight); }));
    CHECK(stops("Scene::add", [&] { scene.add(knight, Shield{}); }));
    CHECK(stops("Scene::remove", [&] { scene.remove<Health>(knight); }));

    EventBus bus;
    CHECK(stops("EventBus", [&] { bus.emit(Ping{}); }));
    CHECK(stops("EventBus", [&] { bus.enqueue(Ping{}); }));
    CHECK(stops("EventBus", [&] { bus.flush(); }));

    const auto play = [](bool later) {
        Game game;
        addBehavior<LoopDestroyer>(game.scene(), game.scene().createEntity()).later = later;
        game.run(1);
    };
    CHECK(stopsNaming("destroy()", [&] { play(false); }));
    CHECK(stopsNaming("destroyAfter()", [&] { play(true); }));
}

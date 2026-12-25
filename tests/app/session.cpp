// An engine's one session: the frames it runs, how its wait and its run end, and what its end leaves to its process.

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "vkm_log/assert.h"
#include "vkm_platform/threading/thread_pool.h"

#include "core/clock.h"
#include "core/system.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

class Recorder : public System {
    public:
        Recorder(std::vector<std::string>& log, std::string name) : m_log(log), m_name(std::move(name)) {}
        ~Recorder() override = default;

        Recorder(const Recorder& other) = delete;
        Recorder& operator=(const Recorder& other) = delete;

        Recorder(Recorder && other) = delete;
        Recorder& operator=(Recorder && other) = delete;

    public:
        void init(FrameContext&) override { m_log.push_back(m_name + " init"); }
        void fixedUpdate(FrameContext&) override { m_log.push_back(m_name + " tick"); }
        void update(FrameContext&) override { m_log.push_back(m_name + " frame"); }
        void shutdown(FrameContext&) override { m_log.push_back(m_name + " shutdown"); }

    private:
        std::vector<std::string>& m_log;
        std::string               m_name;
};

} // namespace

TEST("a session that ends leaves the pool its workers, for the next one in the process") {
    Vkm::Platform::startPool(1);
    {
        Game first;
        first.run(1);
    }
    CHECK(Vkm::Platform::workerCount() == 1u);
    Game next;
    next.run(1);
    CHECK(Vkm::Platform::workerCount() == 1u);
}

TEST("a host runs frames until what it waits on is there, and the session goes on into run") {
    Game game;
    game.engine().clock().setPaused(true);
    std::vector<std::string> log;
    game.engine().addSystem<Recorder>(SystemStage::Simulation, log, "sim");
    int asked = 0;
    REQUIRE(game.engine().runUntil([&] { return ++asked > 3; }));
    CHECK(log == std::vector<std::string>({"sim init", "sim frame", "sim frame", "sim frame"}));

    // A system added once the frames have begun is set up at once, and the session goes on into run.
    game.engine().addSystem<Recorder>(SystemStage::Simulation, log, "late");
    CHECK(log.back() == "late init");
    game.run(2);
    CHECK(std::count(log.begin(), log.end(), "sim init") == 1);
    CHECK(std::count(log.begin(), log.end(), "late frame") == 2);
    CHECK(log.back() == "sim shutdown");
}

TEST("a window closed while a host waits ends the wait, and the session ends with the engine") {
    std::vector<std::string> log;
    {
        Game game;
        game.engine().clock().setPaused(true);
        game.engine().addSystem<Recorder>(SystemStage::Simulation, log, "sim");
        game.engine().quit();
        CHECK(!game.engine().runUntil([] { return false; }));
    }
    CHECK(log == std::vector<std::string>({"sim init", "sim shutdown"}));
}

TEST("an engine runs one session: run or runUntil once it has ended stops at an assert, or where asserts are off is said and runs no frame") {
    std::vector<std::string> log;
    Game game;
    game.engine().addSystem<Recorder>(SystemStage::Simulation, log, "sim");
    game.run(1, {}, 0);
    REQUIRE(log == std::vector<std::string>({"sim init", "sim frame", "sim shutdown"}));

    if (Vkm::Log::ASSERTS) {
        CHECK(inChild([&] { game.engine().run(); }) == Ended::Stopped);
        CHECK(inChild([&] { game.engine().runUntil([] { return false; }); }) == Ended::Stopped);
        return;
    }
    game.engine().run();
    CHECK(!game.engine().runUntil([] { return false; }));
    CHECK(log.size() == 3u);
    CHECK(countInLog("an Engine runs one") == 2);
}

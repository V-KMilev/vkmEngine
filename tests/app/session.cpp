// An engine's one session: the frames it runs, how its wait and its run end, and what its end leaves to its process.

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

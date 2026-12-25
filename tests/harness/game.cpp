#include "harness/game.h"

#include <utility>

#include "core/clock.h"
#include "core/input_map.h"
#include "io/project/project.h"
#include "net/net_session.h"

#include "harness/world.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

namespace {

class Driver : public System {
    public:
        Driver(int frames, int steps, std::function<bool(int)> each)
            : m_frames(frames)
            , m_steps(steps)
            , m_each(std::move(each))
        {}
        ~Driver() override = default;

        Driver(const Driver& other) = delete;
        Driver& operator=(const Driver& other) = delete;

        Driver(Driver && other) = delete;
        Driver& operator=(Driver && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            ++m_frame;
            const bool done = m_each(m_frame);
            awaitColliders(ctx.scene, ctx.resources);
            if (done || m_frame >= m_frames) ctx.ending = true;
            else ctx.clock.requestStep(m_steps);
        }

    private:
        int                      m_frames = 0;
        int                      m_steps  = 0;
        int                      m_frame  = 0;
        std::function<bool(int)> m_each;
};

Project projectAt(const Vkm::Engine::Engine& engine, uint32_t tickRate) {
    Project project = engine.project();
    project.tickRate = tickRate;
    return project;
}

} // namespace

Game::Game(uint32_t tickRate, App::Shows shows)
    : m_systems(App::setupEngineApp(m_engine, shows))
{
    m_engine.clock().setTickRate(tickRate);
}

Game::~Game() = default;

void Game::run(int frames, const std::function<void(int frame)>& each, int steps) {
    runUntil(frames, [each](int frame) {
        if (each) each(frame);
        return false;
    }, steps);
}

int Game::runUntil(int most, const std::function<bool(int frame)>& done, int steps) {
    int at = -1;
    m_engine.addSystem<Driver>(SystemStage::Editor, most, steps, [&at, done](int frame) {
        if (at < 0 && done(frame)) at = frame;
        return at >= 0;
    });
    m_engine.clock().setPaused(true);
    m_engine.clock().requestStep(steps);
    m_engine.run();
    return at;
}

void Game::giveGame(const Project& project) {
    const InputMap& input = m_engine.input();
    m_engine.net().close();
    m_engine.net().setGame(project, input.actionCount(), input.actionFingerprint());
}

bool Game::serve(uint16_t port, uint32_t maxPlayers, uint32_t tickRate) {
    giveGame(projectAt(m_engine, tickRate));
    return m_engine.net().serve(port, maxPlayers);
}

bool Game::join(const Network::Address& server, uint32_t tickRate) {
    giveGame(projectAt(m_engine, tickRate));
    return m_engine.net().connect(server);
}

} // namespace Vkm::Test

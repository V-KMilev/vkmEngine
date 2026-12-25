#include "harness/lockstep.h"

#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

#include "core/clock.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/world.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

namespace {

// While a collider is being built no tick runs, and all those requested meanwhile would run in the first frame after it.
void requestTicks(Scene& scene, const ResourceManager& resources, Clock& clock, int ticks) {
    awaitColliders(scene, resources);
    clock.requestStep(ticks);
}

// The server is 0.
class Baton {
    public:
        Baton()  = default;
        ~Baton() = default;

        Baton(const Baton& other) = delete;
        Baton& operator=(const Baton& other) = delete;

        Baton(Baton && other) = delete;
        Baton& operator=(Baton && other) = delete;

    public:
        void end() {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_over = true;
            }
            m_changed.notify_all();
        }

        void pass(int to) {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_holder = to;
            }
            m_changed.notify_all();
        }

        bool await(int who) {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_changed.wait(lock, [&] { return m_holder == who || m_over; });
            return m_over;
        }

    private:
        std::mutex              m_mutex;
        std::condition_variable m_changed;
        int                     m_holder = 0;
        bool                    m_over   = false;
};

// The hook runs after the last end's turn.
struct Run {
    const int*               frames = nullptr;  // The run's last frame, which the hook may bring forward.
    int                      ticks  = 1;
    std::function<void(int)> each;
    Relay*                   relay  = nullptr;
};

class Turn : public System {
    public:
        Turn(Baton& baton, int self, int ends, Run run)
            : m_baton(baton)
            , m_self(self)
            , m_ends(ends)
            , m_run(std::move(run))
        {}
        ~Turn() override = default;

        Turn(const Turn& other) = delete;
        Turn& operator=(const Turn& other) = delete;

        Turn(Turn && other) = delete;
        Turn& operator=(Turn && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            ++m_frame;
            // The ends close in a frame after the test's last, so a test never sees the server's goodbye.
            const bool last  = m_frame > *m_run.frames;
            const bool final = m_self == m_ends - 1;
            if (final && m_run.each && !last) m_run.each(m_frame);
            if (last) ctx.ending = true;
            else requestTicks(ctx.scene, ctx.resources, ctx.clock, m_run.ticks);
            if (m_run.relay) m_run.relay->pump();
            // runLockstep passes the last turn when the run ends.
            if (last) return;
            m_baton.pass(final ? 0 : m_self + 1);
            if (m_baton.await(m_self)) ctx.ending = true;
            if (m_run.relay) m_run.relay->pump();
        }

    private:
        Baton& m_baton;
        int    m_self  = 0;
        int    m_ends  = 0;
        Run    m_run;
        int    m_frame = 0;
};

} // namespace

Network::Address loopback(uint16_t port) { return Network::Address{0x7F000001u, port}; }

Relay::Relay(uint16_t serverPort, Rule rule, int holdTurns)
    : m_server(loopback(serverPort))
    , m_rule(std::move(rule))
    , m_hold(holdTurns)
{
    REQUIRE(m_front.open(0));
    REQUIRE(m_back.open(0));
}

Network::Address Relay::address() const { return loopback(m_front.localPort()); }

void Relay::pump() {
    ++m_turn;
    std::vector<uint8_t> bytes;
    Network::Address from;
    const auto take = [&](Network::UdpSocket& socket, bool up) {
        while (socket.receive(bytes, from)) {
            if (up) m_client = from;
            if (m_cut) continue;
            const size_t index = m_index[up]++;
            if (m_rule && !m_rule(index, up, bytes)) continue;
            m_held.push_back({m_turn + m_hold, up, bytes});
            if (up && m_twice) m_held.push_back({m_turn + m_hold, up, bytes});
        }
    };
    take(m_front, true);
    take(m_back, false);
    while (!m_stalled && !m_held.empty() && m_held.front().due <= m_turn) {
        const Held& held = m_held.front();
        if (held.up) m_back.send(m_server, held.bytes.data(), held.bytes.size());
        else if (m_client) m_front.send(m_client, held.bytes.data(), held.bytes.size());
        ++m_passed;
        m_held.pop_front();
    }
}

void runLockstep(
    const std::vector<Game*>& ends,
    int frames,
    const std::function<void(int frame)>& each,
    Relay* relay,
    int ticks
) {
    runLockstepUntil(ends, frames, [&](int frame) {
        if (each) each(frame);
        return false;
    }, relay, ticks);
}

int runLockstepUntil(
    const std::vector<Game*>& ends,
    int most,
    const std::function<bool(int frame)>& done,
    Relay* relay,
    int ticks
) {
    Baton baton;
    // Read and written only in turns, which the baton orders.
    int frames = most;
    int at     = -1;
    const auto each = [&](int frame) {
        if (!done(frame)) return;
        at     = frame;
        frames = frame;
    };
    const int count = static_cast<int>(ends.size());
    for (int i = 0; i < count; ++i) {
        ends[i]->engine().addSystem<Turn>(
            SystemStage::Editor,
            baton,
            i,
            count,
            Run{&frames, ticks, i == count - 1 ? std::function<void(int)>(each) : nullptr, relay}
        );
        ends[i]->clock().setPaused(true);
        requestTicks(ends[i]->scene(), ends[i]->resources(), ends[i]->clock(), ticks);
    }

    // An end's last turn lasts until its engine has ended, so two engines never run at once. A REQUIRE that fails ends every run, and is rethrown here.
    std::vector<std::exception_ptr> failed(ends.size());
    std::vector<std::thread> threads;
    for (int i = 0; i < count; ++i) {
        threads.emplace_back([&, i] {
            baton.await(i);
            try {
                ends[i]->engine().run();
            } catch (...) {
                failed[i] = std::current_exception();
                baton.end();
            }
            baton.pass((i + 1) % count);
        });
    }
    for (std::thread& thread : threads) thread.join();
    for (const std::exception_ptr& error : failed) {
        if (error) std::rethrow_exception(error);
    }
    return at;
}

void runLockstep(
    Game& server,
    Game& client,
    int frames,
    const std::function<void(int frame)>& each,
    Relay* relay
) {
    runLockstep({&server, &client}, frames, each, relay);
}

} // namespace Vkm::Test

// How long a frame lasts under the loading screen, and what the Engine says of each as it ends.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#include "vkm_platform/glfw_api.h"
#include "vkm_platform/time/frame_pacer.h"
#include "vkm_platform/window/window.h"

#include "core/clock.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/frame_times.h"
#include "core/frame_context.h"
#include "core/frame_work.h"
#include "core/system.h"
#include "resource/resource_manager.h"
#include "system/loading/loading_system.h"
#include "system/render/render_backend.h"
#include "system/render/render_system.h"

#include "harness/backend.h"
#include "harness/bare_surface.h"
#include "harness/check.h"
#include "harness/game.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr int OWED    = 8;     // Frames that the backend takes to bring the world up.
constexpr int IN_PLAY = 4;     // Frames timed once the world is uncovered.
constexpr int MOST    = 1000;  // A run is stopped after this many frames.

class Owing : public BlankBackend {
    public:
        Owing() = default;
        ~Owing() override = default;

        Owing(const Owing& other) = delete;
        Owing& operator=(const Owing& other) = delete;

        Owing(Owing && other) = delete;
        Owing& operator=(Owing && other) = delete;

    public:
        void render(const RenderView& view, const ResourceManager&) override {
            if (++m_drawn >= OWED && view.arrival) view.arrival->finish();
        }

    private:
        int m_drawn = 0;
};

class Display : public System {
    public:
        explicit Display(float named) : m_refresh(named) {}
        ~Display() override = default;

        Display(const Display& other) = delete;
        Display& operator=(const Display& other) = delete;

        Display(Display && other) = delete;
        Display& operator=(Display && other) = delete;

    public:
        void init(FrameContext& ctx) override { ctx.refresh = m_refresh; }
        void update(FrameContext& ctx) override { m_refresh = ctx.refresh; }

        float refresh() const { return m_refresh; }

    private:
        float m_refresh = 0.0f;  // In seconds. 0 means the display names none.
};

// Keeps, as each frame begins, when it began and the times of the frame before it.
class Waits : public System {
    public:
        struct Seen {
            FrameWork::TimePoint began;
            FrameTimes           before;
        };

        Waits() = default;
        ~Waits() override = default;

        Waits(const Waits& other) = delete;
        Waits& operator=(const Waits& other) = delete;

        Waits(Waits && other) = delete;
        Waits& operator=(Waits && other) = delete;

    public:
        void update(FrameContext& ctx) override { m_frames.push_back({ctx.clock.frameBegan(), ctx.times}); }

        const std::vector<Seen>& frames() const { return m_frames; }

    private:
        std::vector<Seen> m_frames;
};

// Takes as long as a frame's work.
class Slow : public System {
    public:
        explicit Slow(std::chrono::milliseconds lasts) : m_lasts(lasts) {}
        ~Slow() override = default;

        Slow(const Slow& other) = delete;
        Slow& operator=(const Slow& other) = delete;

        Slow(Slow && other) = delete;
        Slow& operator=(Slow && other) = delete;

    public:
        void update(FrameContext&) override {
            // A sleep on Windows may end early.
            const auto until = std::chrono::steady_clock::now() + m_lasts;
            while (std::chrono::steady_clock::now() < until) std::this_thread::sleep_until(until);
        }

    private:
        std::chrono::milliseconds m_lasts;
};

class TimedBackend : public BlankBackend {
    public:
        static constexpr double GPU     = 0.005;
        static constexpr double LATENCY = 0.02;

        TimedBackend() = default;
        ~TimedBackend() override = default;

        TimedBackend(const TimedBackend& other) = delete;
        TimedBackend& operator=(const TimedBackend& other) = delete;

        TimedBackend(TimedBackend && other) = delete;
        TimedBackend& operator=(TimedBackend && other) = delete;

    public:
        std::optional<double> gpuSeconds() const override { return GPU; }
        std::optional<double> latency() const override { return LATENCY; }
};

struct Frame {
    FrameWork::TimePoint began;
    bool                 covered = false;
};

std::vector<Frame> arrive(int cap) {
    std::vector<Frame> frames;
    Game game;
    game.engine().pacer().setRate(cap);
    game.engine().addSystem<Display>(SystemStage::Input, FrameWork::DEFAULT_REFRESH);
    game.systems().render.setBackend(std::make_unique<Owing>(), game.engine().window());
    game.engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    game.engine().sceneChange().coverUntilReady();
    int uncovered = 0;
    game.runUntil(MOST, [&](int) {
        const bool covered = game.engine().sceneChange().covered();
        frames.push_back({game.clock().frameBegan(), covered});
        uncovered += covered ? 0 : 1;
        return uncovered > IN_PLAY;
    });
    return frames;
}

int coveredIn(const std::vector<Frame>& frames) {
    int covered = 0;
    for (const Frame& frame : frames) covered += frame.covered ? 1 : 0;
    return covered;
}

} // namespace

TEST("a frame cap holds the frames in play and none that the loading screen covers, so a load takes no longer with one") {
    constexpr int CAP = 10;
    constexpr double PERIOD = 1.0 / CAP;
    const std::vector<Frame> frames = arrive(CAP);
    const int covered = coveredIn(frames);
    REQUIRE(covered >= OWED);
    REQUIRE(static_cast<int>(frames.size()) == covered + IN_PLAY + 1);

    // A cap counts from the end of the first frame that waits for it, and never holds that one.
    const FrameWork::TimePoint lifted = frames[static_cast<size_t>(covered)].began;
    CHECK(std::chrono::duration<double>(lifted - frames.front().began).count() < (covered - 1) * PERIOD);
    CHECK(std::chrono::duration<double>(frames.back().began - lifted).count() >= (IN_PLAY - 1) * PERIOD);
}

TEST("a frame in play of a minimized window lasts a refresh of the display, without a cap too") {
    // GLFW's null platform has one monitor, at 60 Hz.
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
    Game windowed;
    windowed.engine().openWindow(
        "test",
        Vkm::Platform::WindowMode::Windowed,
        std::make_unique<BareSurface>()
    );
    const Waits& waits = windowed.engine().addSystem<Waits>(SystemStage::Input);
    glfwIconifyWindow(windowed.engine().window()->glfwWindow());
    windowed.run(IN_PLAY + 1);

    const std::vector<Waits::Seen>& frames = waits.frames();
    REQUIRE(static_cast<int>(frames.size()) == IN_PLAY + 1);
    for (size_t i = 1; i < frames.size(); ++i) {
        const double lasted = std::chrono::duration<double>(frames[i].began - frames[i - 1].began).count();
        // A microsecond for the clock's nanosecond steps and a float's rounding.
        CHECK(lasted >= FrameWork::DEFAULT_REFRESH - 1e-6);
    }
}

TEST("the work ahead of need takes its share of the last frame in play, and never more than its share of a refresh") {
    // Frames shorter than a refresh, and longer ones.
    for (const uint32_t rate : {240u, 20u}) {
        Game game(rate);
        game.engine().addSystem<Display>(SystemStage::Input, FrameWork::DEFAULT_REFRESH);
        game.run(IN_PLAY);
        const float lasts = std::min(game.clock().deltaTime(), FrameWork::DEFAULT_REFRESH);
        CHECK(game.engine().work().share() == double(FrameWork::PLAY_SHARE) * double(lasts));
    }
}

TEST("a session takes its display's refresh off its window") {
    // GLFW's null platform has one monitor, at 60 Hz.
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
    Game windowed;
    windowed.engine().openWindow(
        "test",
        Vkm::Platform::WindowMode::Windowed,
        std::make_unique<BareSurface>()
    );
    const Display& shown = windowed.engine().addSystem<Display>(SystemStage::Simulation, 0.0f);
    windowed.run(1);
    CHECK(shown.refresh() == 1.0f / 60.0f);
}

TEST("a frame reads how long the one before it worked and waited, which fit in that frame, what the GPU took and the latency") {
    constexpr int  RATE   = 20;
    constexpr int  FRAMES = 10;
    constexpr auto WORK   = std::chrono::milliseconds(10);  // A fifth of a frame at RATE, so each frame waits for the cap.
    Game game;
    game.engine().pacer().setRate(RATE);
    game.systems().render.setBackend(std::make_unique<TimedBackend>(), nullptr);
    const Waits& waits = game.engine().addSystem<Waits>(SystemStage::Input);
    game.engine().addSystem<Slow>(SystemStage::Simulation, WORK);
    game.run(FRAMES);

    const std::vector<Waits::Seen>& frames = waits.frames();
    REQUIRE(static_cast<int>(frames.size()) == FRAMES);
    for (size_t i = 1; i < frames.size(); ++i) {
        const double frame = std::chrono::duration<double>(frames[i].began - frames[i - 1].began).count();
        const FrameTimes& times = frames[i].before;
        CHECK(times.worked >= std::chrono::duration<double>(WORK).count());
        CHECK(times.waited > 0.0);
        CHECK(times.worked + times.waited <= frame);
        CHECK(times.gpu == TimedBackend::GPU);
        CHECK(times.latency == TimedBackend::LATENCY);
    }
}

// How long a frame lasts under the loading screen, and what the Engine says of each as it ends.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "vkm_platform/glfw_api.h"
#include "vkm_platform/time/frame_pacer.h"
#include "vkm_platform/window/window.h"

#include "core/clock.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/render_readiness.h"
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
#include "harness/watch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr int   OWED    = 8;       // Frames that the backend takes to bring the world up.
constexpr int   IN_PLAY = 4;       // Frames timed once the world is uncovered.
constexpr int   MOST    = 1000;    // A run is stopped after this many frames.
constexpr float SLOW    = 100.0f;  // A display's refresh in seconds. A frame with nothing to do is over long before any share of it.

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
        explicit Display(float named, float inPlay = 0.0f) : m_refresh(named), m_inPlay(inPlay) {}
        ~Display() override = default;

        Display(const Display& other) = delete;
        Display& operator=(const Display& other) = delete;

        Display(Display && other) = delete;
        Display& operator=(Display && other) = delete;

    public:
        void init(FrameContext& ctx) override { ctx.refresh = m_refresh; }
        void update(FrameContext& ctx) override {
            if (m_inPlay > 0.0f && !ctx.sceneChange.covered()) ctx.refresh = m_inPlay;
            m_refresh = ctx.refresh;
        }

        float refresh() const { return m_refresh; }

    private:
        float m_refresh = 0.0f;  // In seconds. 0 means the display names none.
        float m_inPlay  = 0.0f;  // In seconds. 0 keeps the first one.
};

// Keeps, as each frame begins, when it began and what the frame before it waited in present.
class Waits : public System {
    public:
        struct Seen {
            FrameWork::TimePoint began;
            double               workedBefore = 0.0;  // In seconds.
            double               waitedBefore = 0.0;
        };

        Waits() = default;
        ~Waits() override = default;

        Waits(const Waits& other) = delete;
        Waits& operator=(const Waits& other) = delete;

        Waits(Waits && other) = delete;
        Waits& operator=(Waits && other) = delete;

    public:
        void update(FrameContext& ctx) override { m_frames.push_back({ctx.clock.frameBegan(), ctx.times.worked, ctx.times.waited}); }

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

// What the end of a frame did, in its order.
struct End {
    std::vector<std::string> steps;
    FrameWork::TimePoint     began;  // As the backend was told it.
    bool                     vsync   = false;
    double                   refresh = 0.0;
};

class NotedSurface : public BareSurface {
    public:
        explicit NotedSurface(End& end) : m_end(end) {}
        ~NotedSurface() override = default;

        NotedSurface(const NotedSurface& other) = delete;
        NotedSurface& operator=(const NotedSurface& other) = delete;

        NotedSurface(NotedSurface && other) = delete;
        NotedSurface& operator=(NotedSurface && other) = delete;

    public:
        void present(GLFWwindow*) override { m_end.steps.push_back("swapped"); }

    private:
        End& m_end;
};

class NotedBackend : public BlankBackend {
    public:
        static constexpr double GPU     = 0.005;
        static constexpr double LATENCY = 0.02;

        explicit NotedBackend(End& end) : m_end(end) {}
        ~NotedBackend() override = default;

        NotedBackend(const NotedBackend& other) = delete;
        NotedBackend& operator=(const NotedBackend& other) = delete;

        NotedBackend(NotedBackend && other) = delete;
        NotedBackend& operator=(NotedBackend && other) = delete;

    public:
        std::optional<double> gpuSeconds() const override { return GPU; }
        std::optional<double> latency() const override { return LATENCY; }
        void drawn() override { m_end.steps.push_back("drawn"); }
        void presented(std::chrono::steady_clock::time_point began, bool vsync, double refresh) override {
            m_end.steps.push_back("presented");
            m_end.began   = began;
            m_end.vsync   = vsync;
            m_end.refresh = refresh;
        }

    private:
        End& m_end;
};

struct Frame {
    FrameWork::TimePoint began;
    FrameWork::TimePoint until;            // When a covered frame's work ends. In play it is the end of time.
    bool                 covered = false;
};

std::vector<Frame> arrive(bool screen, float refresh, float inPlay, int cap = 0) {
    std::vector<Frame> frames;
    Game game;
    game.engine().pacer().setRate(cap);
    game.engine().addSystem<Display>(SystemStage::Input, refresh, inPlay);
    game.systems().render.setBackend(std::make_unique<Owing>(), game.engine().window());
    if (screen) game.engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    game.engine().sceneChange().coverUntilReady();
    int uncovered = 0;
    game.runUntil(MOST, [&](int) {
        const bool covered = game.engine().sceneChange().covered();
        frames.push_back({game.clock().frameBegan(), game.engine().work().until(), covered});
        uncovered += covered ? 0 : 1;
        return uncovered > IN_PLAY;
    });
    return frames;
}

int checkRested(const std::vector<Frame>& frames) {
    int rested = 0;
    for (size_t i = 0; i + 1 < frames.size(); ++i) {
        if (!frames[i].covered || frames[i].until == FrameWork::TimePoint::max()) continue;
        CHECK(frames[i + 1].began >= frames[i].until);
        ++rested;
    }
    return rested;
}

void checkWentOn(const std::vector<Frame>& frames, size_t first) {
    for (size_t i = first; i + 1 < frames.size(); ++i) {
        const float lasted = std::chrono::duration<float>(frames[i + 1].began - frames[i].began).count();
        CHECK(lasted < std::min(FrameWork::COVER_SHARE, FrameWork::PLAY_SHARE) * SLOW);
    }
}

int coveredIn(const std::vector<Frame>& frames) {
    int covered = 0;
    for (const Frame& frame : frames) covered += frame.covered ? 1 : 0;
    return covered;
}

} // namespace

TEST("a frame the loading screen covers lasts its share of the display's refresh, of a 60 Hz one's where the display names none, however little it does, and one in play rests none") {
    for (const float named : {1.0f / 144.0f, 0.0f}) {
        const std::vector<Frame> frames = arrive(true, named, SLOW);
        CHECK(checkRested(frames) >= OWED);
        const float refresh = named > 0.0f ? named : FrameWork::DEFAULT_REFRESH;
        for (const Frame& frame : frames) {
            if (frame.until == FrameWork::TimePoint::max()) continue;
            // A microsecond for the clock's nanosecond steps and a float's rounding.
            const float seconds = std::chrono::duration<float>(frame.until - frame.began).count();
            CHECK_NEAR(seconds, FrameWork::COVER_SHARE * refresh, 1e-6f);
        }
        // The world is covered from the first frame on, and the other frames are in play.
        const int covered = coveredIn(frames);
        REQUIRE(static_cast<int>(frames.size()) == covered + IN_PLAY + 1);
        checkWentOn(frames, static_cast<size_t>(covered));
    }
}

TEST("a frame cap holds the frames in play and none that the loading screen covers, so a load takes no longer with one") {
    constexpr int CAP = 10;
    constexpr double PERIOD = 1.0 / CAP;
    const std::vector<Frame> frames = arrive(true, FrameWork::DEFAULT_REFRESH, 0.0f, CAP);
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

TEST("a host that draws no loading screen rests no frame its world is covered in") {
    const std::vector<Frame> frames = arrive(false, SLOW, SLOW);
    REQUIRE(coveredIn(frames) > 0);
    checkWentOn(frames, 0);
}

TEST("the next frame reads what a frame spent before present and what it waited in it, which together fit in the frame") {
    constexpr int  RATE   = 20;
    constexpr int  FRAMES = 10;
    constexpr auto WORK   = std::chrono::milliseconds(10);  // A fifth of a frame at RATE, so each frame waits for the cap.
    Game game;
    game.engine().pacer().setRate(RATE);
    const Waits& waits = game.engine().addSystem<Waits>(SystemStage::Input);
    game.engine().addSystem<Slow>(SystemStage::Simulation, WORK);
    game.run(FRAMES);

    const std::vector<Waits::Seen>& frames = waits.frames();
    REQUIRE(static_cast<int>(frames.size()) == FRAMES);
    for (size_t i = 1; i < frames.size(); ++i) {
        const double frame = std::chrono::duration<double>(frames[i].began - frames[i - 1].began).count();
        CHECK(frames[i].workedBefore >= std::chrono::duration<double>(WORK).count());
        CHECK(frames[i].waitedBefore > 0.0);
        CHECK(frames[i].workedBefore + frames[i].waitedBefore <= frame);
    }
}

TEST("the backend is told that a frame is drawn before the window presents it, and after that when the frame began, whether vsync is on and the display's refresh") {
    // GLFW's null platform has one monitor, at 60 Hz.
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
    for (const bool vsync : {false, true}) {
        End  end;
        Game windowed;
        windowed.engine().openWindow("test", Vkm::Platform::WindowMode::Windowed, std::make_unique<NotedSurface>(end));
        windowed.engine().window()->setVSync(vsync);
        windowed.systems().render.setBackend(std::make_unique<NotedBackend>(end), windowed.engine().window());
        windowed.run(1);
        CHECK(end.steps == std::vector<std::string>({"drawn", "swapped", "presented"}));
        CHECK(end.began == windowed.clock().frameBegan());
        CHECK(end.vsync == vsync);
        CHECK(end.refresh == 1.0f / 60.0f);
    }
}

TEST("in a host with no window a frame is drawn and never presented") {
    End  end;
    Game game;
    game.systems().render.setBackend(std::make_unique<NotedBackend>(end), nullptr);
    game.run(2);
    CHECK(end.steps == std::vector<std::string>({"drawn", "drawn"}));
}

TEST("a frame's times hold the backend's: what the GPU took for a frame, and the latency") {
    End  end;
    Game game;
    game.systems().render.setBackend(std::make_unique<NotedBackend>(end), nullptr);
    const Watch& seen = watch(game);
    FrameTimes times;
    game.run(1, [&](int) { times = seen.frame().times; });
    CHECK(times.gpu == NotedBackend::GPU);
    CHECK(times.latency == NotedBackend::LATENCY);
}

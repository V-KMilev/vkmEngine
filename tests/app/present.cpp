// Frames under the loading screen each last a fixed share of the display's refresh.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "vkm_platform/glfw_api.h"
#include "vkm_platform/window/window.h"
#include "vkm_platform/window/window_surface.h"

#include "core/frame/arrival_stages.h"
#include "core/frame/render_readiness.h"
#include "core/frame/scene_change.h"
#include "core/frame_context.h"
#include "core/frame_work.h"
#include "core/system.h"
#include "system/loading/loading_system.h"
#include "system/render/render_backend.h"
#include "system/render/render_system.h"

#include "harness/backend.h"
#include "harness/check.h"
#include "harness/world.h"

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

class BareSurface : public Vkm::Platform::WindowSurface {
    public:
        BareSurface() = default;
        ~BareSurface() override = default;

        BareSurface(const BareSurface& other) = delete;
        BareSurface& operator=(const BareSurface& other) = delete;

        BareSurface(BareSurface && other) = delete;
        BareSurface& operator=(BareSurface && other) = delete;

    public:
        std::string hint() const override {
            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            return "no graphics API";
        }
        void attach(GLFWwindow*) override {}
        void present(GLFWwindow*) override {}
        void setVSync(GLFWwindow*, bool) override {}
};

struct Frame {
    FrameWork::TimePoint began;
    FrameWork::TimePoint until;            // When a covered frame's work ends. In play it is the end of time.
    bool                 covered = false;
};

std::vector<Frame> arrive(bool screen, float refresh, float inPlay) {
    std::vector<Frame> frames;
    Game game;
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

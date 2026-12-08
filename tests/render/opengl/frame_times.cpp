// What the GPU takes for a frame, and when a presented one counts as shown. No display is here, so WaitingGpu stands for the GPU's wait at the swap.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <thread>
#include <utility>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/timer_ring.h"
#include "vkm_opengl/core/gl.h"

#include "core/frame/frame_times.h"
#include "core/frame_context.h"
#include "core/system.h"
#include "frame/gl_frame_times.h"

#include "harness/check.h"
#include "harness/scratch.h"
#include "harness/watch.h"
#include "render/opengl/gpu.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

using SteadyClock = std::chrono::steady_clock;

constexpr glm::uvec2 SURFACE{640u, 360u};
constexpr auto       APART  = std::chrono::milliseconds(1);     // Far more than a time of the GPU's is off by, as it is placed on the CPU's clock.
constexpr auto       LONGER = std::chrono::milliseconds(1500);  // Longer than the swaps are watched for.

double secondsSince(SteadyClock::time_point then) { return std::chrono::duration<double>(SteadyClock::now() - then).count(); }

void requireTimer() {
    GLint bits = 0;
    glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
    if (bits == 0) skip("the driver's timestamps have no bits");
}

// Keeps a graphics card at work for far longer than the thread takes to ask for it. A software renderer does it on that thread.
class LongWork {
    public:
        LongWork() {
            glCreateTextures(GL_TEXTURE_2D, 1, &m_texture);
            glTextureStorage2D(m_texture, 1, GL_RGBA16F, SIZE, SIZE);
            glCreateFramebuffers(1, &m_target);
            glNamedFramebufferTexture(m_target, GL_COLOR_ATTACHMENT0, m_texture, 0);
        }
        ~LongWork() {
            glDeleteFramebuffers(1, &m_target);
            glDeleteTextures(1, &m_texture);
        }

        LongWork(const LongWork& other) = delete;
        LongWork& operator=(const LongWork& other) = delete;

        LongWork(LongWork && other) = delete;
        LongWork& operator=(LongWork && other) = delete;

    public:
        void draw() const {
            constexpr int HALF = SIZE / 2;
            for (int i = 0; i < TIMES; ++i) {
                glBlitNamedFramebuffer(m_target, m_target, 0, 0, HALF, HALF, HALF, HALF, SIZE, SIZE, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            }
        }

    private:
        static constexpr int SIZE  = 4096;
        static constexpr int TIMES = 64;

    private:
        GLuint m_texture = 0;
        GLuint m_target  = 0;
};

// Draws after the renderer, as the editor does its windows, and keeps the shortest time that the GPU took for it.
class DrawsAfter : public System {
    public:
        DrawsAfter() = default;
        ~DrawsAfter() override = default;

        DrawsAfter(const DrawsAfter& other) = delete;
        DrawsAfter& operator=(const DrawsAfter& other) = delete;

        DrawsAfter(DrawsAfter && other) = delete;
        DrawsAfter& operator=(DrawsAfter && other) = delete;

    public:
        void update(FrameContext&) override {
            m_ring.start();
            m_work.draw();
            m_ring.stop();
            while (const std::optional<Vkm::OpenGL::TimerRing::Timed> timed = m_ring.read()) {
                const double took = static_cast<double>(timed->nanoseconds) * 1e-9;
                m_least = std::min(m_least.value_or(took), took);
            }
        }

        const std::optional<double>& least() const { return m_least; }

    private:
        LongWork               m_work;
        Vkm::OpenGL::TimerRing m_ring{1};
        std::optional<double>  m_least;
};

// The GPU's timer once it went on, or was set back, while the machine slept.
class JumpedTimer {
    public:
        explicit JumpedTimer(std::chrono::nanoseconds jump) {
            s_jump   = static_cast<GLuint64>(jump.count());
            s_result = std::exchange(glad_glGetQueryObjectui64v, result);
        }
        ~JumpedTimer() { glad_glGetQueryObjectui64v = s_result; }

        JumpedTimer(const JumpedTimer& other) = delete;
        JumpedTimer& operator=(const JumpedTimer& other) = delete;

        JumpedTimer(JumpedTimer && other) = delete;
        JumpedTimer& operator=(JumpedTimer && other) = delete;

    private:
        static void GLAPIENTRY result(GLuint query, GLenum name, GLuint64* value) {
            s_result(query, name, value);
            *value += s_jump;
        }

    private:
        inline static PFNGLGETQUERYOBJECTUI64VPROC s_result = nullptr;
        inline static GLuint64                     s_jump   = 0;
};

// A GPU that is behind: it answers as many spans as it was let, and no more.
class LateGpu {
    public:
        LateGpu() {
            s_left   = 0;
            s_answer = std::exchange(glad_glGetQueryObjectiv, answer);
        }
        ~LateGpu() { glad_glGetQueryObjectiv = s_answer; }

        LateGpu(const LateGpu& other) = delete;
        LateGpu& operator=(const LateGpu& other) = delete;

        LateGpu(LateGpu && other) = delete;
        LateGpu& operator=(LateGpu && other) = delete;

    public:
        void let(int spans) { s_left = spans; }

    private:
        static void GLAPIENTRY answer(GLuint query, GLenum name, GLint* value) {
            s_answer(query, name, value);
            if (name == GL_QUERY_RESULT_AVAILABLE && s_left-- <= 0) *value = GL_FALSE;
        }

    private:
        inline static PFNGLGETQUERYOBJECTIVPROC s_answer = nullptr;
        inline static int                       s_left   = 0;
};

// A GPU that waits at the swap while this lives, as one does for a display: the time past the swap is taken only at the end.
class WaitingGpu {
    public:
        WaitingGpu() { s_counter = std::exchange(glad_glQueryCounter, counter); }
        ~WaitingGpu() {
            glad_glQueryCounter = s_counter;
            glQueryCounter(s_query, GL_TIMESTAMP);
        }

        WaitingGpu(const WaitingGpu& other) = delete;
        WaitingGpu& operator=(const WaitingGpu& other) = delete;

        WaitingGpu(WaitingGpu && other) = delete;
        WaitingGpu& operator=(WaitingGpu && other) = delete;

    private:
        static void GLAPIENTRY counter(GLuint query, GLenum) { s_query = query; }

    private:
        inline static PFNGLQUERYCOUNTERPROC s_counter = nullptr;
        inline static GLuint                s_query   = 0;
};

// Presents a frame that begins now and gives its latency. The GPU waits at its swap for @p wait. The next frame reads the latency, and is never presented.
std::optional<double> play(
    GLFrameTimes& times,
    const glm::uvec2& surface,
    bool vsync,
    std::chrono::duration<double> wait = {},
    double refresh = 0.0
) {
    const SteadyClock::time_point began = SteadyClock::now();
    std::this_thread::sleep_for(APART);
    times.begin(surface);
    times.drawn();
    {
        const WaitingGpu gpu;
        times.presented(began, vsync, refresh);
        std::this_thread::sleep_for(wait);
    }
    glFinish();
    std::this_thread::sleep_for(APART);
    times.begin(surface);
    times.drawn();
    return times.latency();
}

} // namespace

TEST("a frame presented without vsync is shown once the GPU is past its swap, and its latency counts from when it began") {
    constexpr auto BEFORE = std::chrono::milliseconds(500);
    const Device device;
    requireTimer();
    const LongWork swap;
    GLFrameTimes   times;
    SteadyClock::time_point began;
    const auto shown = [&] {
        began = SteadyClock::now() - BEFORE;
        times.begin(SURFACE);
        times.drawn();
        swap.draw();
        times.presented(began, false, 0.0);
        glFinish();
        std::this_thread::sleep_for(APART);
        times.begin(SURFACE);
        times.drawn();
        return times.latency().has_value();
    };
    WAIT_FOR(shown());
    CHECK_NEAR(*times.latency(), secondsSince(began), 0.5 * std::chrono::duration<double>(BEFORE).count());
}

TEST("a frame is shown when the GPU passes its swap, not when the thread next speaks to the GPU") {
    constexpr auto PAUSE = std::chrono::milliseconds(50);
    const Device device;
    requireTimer();
    GLFrameTimes times;
    double returned = 0.0;  // When times.presented() returned, in seconds since the frame began.
    const auto shown = [&] {
        const SteadyClock::time_point began = SteadyClock::now();
        std::this_thread::sleep_for(APART);
        times.begin(SURFACE);
        times.drawn();
        times.presented(began, false, 0.0);
        returned = secondsSince(began);
        std::this_thread::sleep_for(PAUSE);
        glFinish();
        times.begin(SURFACE);
        times.drawn();
        return times.latency().has_value();
    };
    WAIT_FOR(shown());
    CHECK(*times.latency() < returned + 0.5 * std::chrono::duration<double>(PAUSE).count());
}

TEST("a frame's latency is known where three frames wait behind it, as many as a driver's queue holds") {
    constexpr int WAITING = 3;
    constexpr int SPANS   = 2;  // The frame and its swap.
    const Device device;
    requireTimer();
    const auto known = [] {
        GLFrameTimes times;
        LateGpu      gpu;
        for (int i = 0; i <= WAITING; ++i) {
            const SteadyClock::time_point began = SteadyClock::now();
            std::this_thread::sleep_for(APART);
            times.begin(SURFACE);
            times.drawn();
            times.presented(began, false, 0.0);
        }
        glFinish();
        std::this_thread::sleep_for(APART);
        gpu.let(SPANS);
        times.begin(SURFACE);
        times.drawn();
        return times.latency().has_value();
    };
    WAIT_FOR(known());
}

TEST("a frame presented with vsync is shown at no known time where the GPU runs on past its swap, however long its work and the thread's own wait in the swap") {
    const Device device;
    requireTimer();
    const LongWork work;
    for (const bool threadWaits : {false, true}) {
        for (const double refresh : {0.0, 1.0 / 60.0}) {
            GLFrameTimes times;
            const SteadyClock::time_point until = SteadyClock::now() + LONGER;
            // The second frame reads the first one's times, however long a frame takes.
            for (int frame = 0; frame < 2 || SteadyClock::now() < until; ++frame) {
                const SteadyClock::time_point began = SteadyClock::now();
                times.begin(SURFACE);
                if (!threadWaits) work.draw();
                times.drawn();
                if (threadWaits) {
                    // As a driver does before it waits.
                    glFlush();
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
                times.presented(began, true, refresh);
                glFinish();
                REQUIRE(!times.latency());
            }
            CHECK(times.gpuSeconds().has_value());
        }
    }
}

TEST("a frame presented with vsync is shown at a known time once the GPU was seen to wait at the swaps, and a new size or a change of vsync asks for that again") {
    const Device device;
    requireTimer();
    GLFrameTimes times;
    // The first swap only starts the watch, so a wait at it tells nothing yet.
    CHECK(!play(times, SURFACE, true, APART));
    // A wait this long is seen in one frame, however busy the machine is.
    WAIT_FOR(play(times, SURFACE, true, LONGER).has_value());
    WAIT_FOR(play(times, SURFACE, true).has_value());
    CHECK(!play(times, 2u * SURFACE, true, APART));

    WAIT_FOR(play(times, SURFACE, true, LONGER).has_value());
    WAIT_FOR(play(times, SURFACE, false).has_value());
    CHECK(!play(times, SURFACE, true, APART));
}

TEST("the GPU is seen to wait at the swaps under a frame cap slower than the display too") {
    constexpr auto   REFRESH   = std::chrono::duration<double>(1.0 / 60.0);  // The display's.
    constexpr double REFRESHES = 8.0;                                        // That a frame lasts.
    const Device device;
    requireTimer();
    GLFrameTimes times;
    const auto shown = [&] {
        std::this_thread::sleep_for(REFRESHES * REFRESH);
        return play(times, SURFACE, true, REFRESH, REFRESH.count()).has_value();
    };
    WAIT_FOR(shown());
}

TEST("a time that lies before its frame or ahead of now, as after the machine slept, is no latency") {
    const Device device;
    requireTimer();
    GLFrameTimes times;
    for (const std::chrono::hours jump : {std::chrono::hours(-1), std::chrono::hours(1)}) {
        WAIT_FOR(play(times, SURFACE, false).has_value());
        const JumpedTimer jumped(jump);
        CHECK(!play(times, SURFACE, false));
    }
}

TEST("a frame that is drawn and never presented has the GPU's time and is never shown") {
    const Device device;
    requireTimer();
    GLFrameTimes times;
    // An end with no frame before it is none.
    times.drawn();
    times.presented(SteadyClock::now(), false, 0.0);
    WAIT_FOR(play(times, SURFACE, false).has_value());
    // So many that each takes the place of one before it.
    for (uint32_t i = 0; i < 2 * Vkm::OpenGL::TimerRing::FRAMES_HELD; ++i) {
        times.begin(SURFACE);
        glFinish();
        times.drawn();
        CHECK(!times.latency());
    }
    CHECK(times.gpuSeconds().has_value());
}

TEST("what is drawn after the renderer, as the editor's windows are, is in the GPU's time for the frame and not in its swap") {
    Screen screen;
    requireTimer();
    const DrawsAfter& after = screen.game().engine().addSystem<DrawsAfter>(SystemStage::Editor);
    const Watch& seen = watch(screen.game());
    FrameTimes times;
    screen.play(1, [&](int) { times = seen.frame().times; });
    REQUIRE(times.gpu.has_value());
    REQUIRE(after.least().has_value());
    CHECK(*times.gpu >= *after.least());
}

// What the GPU takes for a frame, and when a presented one counts as shown. No display is here, so WaitingGpu stands for the GPU's wait at the swap.

#include <chrono>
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

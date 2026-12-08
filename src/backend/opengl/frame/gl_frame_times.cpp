#include "frame/gl_frame_times.h"

#include <algorithm>

namespace Vkm::Engine {

namespace {

constexpr std::chrono::seconds WATCHED{1};  ///< How long the swaps are watched before they tell whether the GPU waits in them.
constexpr int LEAST_WAIT = 4;               ///< A GPU that waits there does so for at least one part in so many of the refreshes, unless its work nearly fills them. One that runs on does so for next to none.

} // namespace

GLFrameTimes::GLFrameTimes()  = default;
GLFrameTimes::~GLFrameTimes() = default;

void GLFrameTimes::begin(const glm::uvec2& surface) {
    // The last frame was never presented, as in a host with no window.
    if (m_open == Open::Swap) m_ring.stop();
    if (surface != m_surface) {
        m_surface = surface;
        m_watch   = {};
    }
    // Before the frame's first command: the driver has none of this frame's to catch up with.
    m_clock.follow();
    m_drawn = m_ring.start() / SPANS_PER_FRAME;
    m_open  = Open::Frame;
}

void GLFrameTimes::drawn() {
    if (m_open != Open::Frame) return;
    m_ring.stop();
    // Before this frame takes the place of the oldest one, which the GPU may only just have passed.
    read();
    m_frames[m_drawn % m_frames.size()] = {};
    m_ring.start();
    m_open = Open::Swap;
}

void GLFrameTimes::presented(std::chrono::steady_clock::time_point began, bool vsync, double refresh) {
    if (m_open != Open::Swap) return;
    m_ring.stop();
    m_open = Open::None;
    m_frames[m_drawn % m_frames.size()] = {began, std::chrono::steady_clock::now(), vsync};
    if (vsync != m_vsync) {
        m_vsync = vsync;
        m_watch = {};
    }
    m_refresh = refresh;
    // The check sends the stop to the GPU now. Kept back, it would run with the next frame's commands and count their wait too.
    m_sent.place();
    m_sent.passed();
}

void GLFrameTimes::read() {
    while (const std::optional<Vkm::OpenGL::TimerRing::Timed> timed = m_ring.read()) {
        const std::chrono::nanoseconds took(timed->nanoseconds);
        if (timed->span % SPANS_PER_FRAME == 0) {
            m_gpuSeconds = std::chrono::duration<double>(took).count();
            continue;
        }
        m_latency.reset();
        const Presented& frame = m_frames[timed->span / SPANS_PER_FRAME % m_frames.size()];
        const std::optional<std::chrono::steady_clock::time_point> at = m_clock.place(timed->stopped);
        // The clocks part while the machine sleeps, and until m_clock reads again a time lies before the frame or ahead of now.
        if (!frame.began || !at || *at < *frame.began || *at > std::chrono::steady_clock::now()) continue;
        // A thread that waits in the swap keeps the stop from the GPU meanwhile. That wait can be for an earlier frame, so it tells nothing.
        if (frame.vsync && !m_watch.waits) watch(*at, std::clamp<std::chrono::nanoseconds>(*at - frame.at, {}, took));
        if (!frame.vsync || m_watch.waits) m_latency = std::chrono::duration<double>(*at - *frame.began).count();
    }
}

void GLFrameTimes::watch(std::chrono::steady_clock::time_point shownAt, std::chrono::nanoseconds waited) {
    if (!m_watch.since) {
        m_watch.since = shownAt;
        return;
    }
    ++m_watch.swaps;
    m_watch.waited += waited;
    const std::chrono::duration<double> watched = shownAt - *m_watch.since;
    if (watched < WATCHED) return;
    // A frame waits for one refresh at most, however long a frame cap makes it.
    const std::chrono::duration<double> refreshes = m_watch.swaps * std::chrono::duration<double>(m_refresh);
    const std::chrono::duration<double> most      = m_refresh > 0.0 ? std::min(watched, refreshes) : watched;
    m_watch = {m_watch.waited * LEAST_WAIT >= most, std::nullopt, 0, {}};
}

} // namespace Vkm::Engine

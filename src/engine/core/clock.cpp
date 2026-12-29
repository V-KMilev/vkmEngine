#include "core/clock.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "net/net_session.h"
#include "resource/resource.h"

namespace Vkm::Engine {

static_assert(
    Resource::KEPT_CHANGES == static_cast<size_t>(Config::MAX_FRAME_ACCUMULATOR * static_cast<float>(Config::MAX_TICK_RATE)) + 1,
    "every tick of the longest frame and its update may each commit a change to an asset"
);

void Clock::beginFrame() {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const float wall = m_started ? std::chrono::duration<float>(now - m_last).count() : 0.0f;
    const bool byHand = m_started && (m_paused || m_gamePaused);
    const int asked = std::exchange(m_askedSteps, 0);

    m_deltaTime       = byHand && asked > 0 ? static_cast<float>(asked) * m_fixedStep : wall;
    m_stepped         = byHand && m_pendingSteps > 0;
    m_started         = true;
    m_last            = now;
    m_stepsRun        = 0;
    m_waitedThisFrame = m_worldWaiting;

    const bool  flows    = !m_worldWaiting && !isStopped();
    const float measured = flows ? std::min(m_deltaTime * totalScale(), Config::MAX_FRAME_ACCUMULATOR) : 0.0f;
    m_accumulator = std::min(m_accumulator + measured, Config::MAX_FRAME_ACCUMULATOR);

    m_simDelta = measured + static_cast<float>(m_pendingSteps) * m_fixedStep;

    // The weight follows the delta, so the lag is the same at any frame rate.
    constexpr float SMOOTHING_SECONDS = 0.5f;
    const float weight = m_smoothedDelta > 0.0f
        ? 1.0f - std::exp(-m_deltaTime / SMOOTHING_SECONDS)
        : 1.0f;
    m_smoothedDelta += (m_deltaTime - m_smoothedDelta) * weight;
}

bool Clock::consumeFixedStep() {
    m_ticking = !m_worldWaiting && (m_pendingSteps > 0 || m_accumulator >= m_fixedStep);
    if (!m_ticking) return false;
    if (m_pendingSteps > 0) --m_pendingSteps;
    else                    m_accumulator -= m_fixedStep;

    ++m_stepsRun;
    ++m_tick;
    return true;
}

void Clock::setWorldWaiting(bool waiting) {
    if (waiting && !m_worldWaiting) m_accumulator = 0.0f;
    m_waitedThisFrame = m_waitedThisFrame || waiting;
    m_worldWaiting    = waiting;
}

double worldTime(const NetSession& net, const Clock& clock) {
    return net.worldTime(clock.simTime(), clock.fixedStep());
}

} // namespace Vkm::Engine

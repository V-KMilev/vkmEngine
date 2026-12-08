#include "net/latency/pacing.h"

#include <algorithm>
#include <cmath>

namespace Vkm::Engine {

namespace {

constexpr float SMOOTHING = 0.1f;  ///< How far each reading moves the smoothed low water and its spread, from 0 to 1.

constexpr float SPREAD_MARGIN = 2.0f;  ///< How many times the readings' spread the target adds to queueLeast().

constexpr float SETTLE_SECONDS = 0.25f;  ///< How long the steering takes to correct an error, on top of two round trips. The effect of a change is seen only a round trip later.

constexpr float DRIFT_SHARE = 0.0125f;  ///< The integral's gain per snapshot, as a share of the proportional gain.

} // namespace

void NetPacing::report(uint32_t lowWater, float roundTrip, uint32_t tickRate) {
    const float reading = static_cast<float>(lowWater);

    if (!m_started) {
        m_started = true;
        m_depth   = reading;
    }
    m_depth  += (reading - m_depth) * SMOOTHING;
    m_spread += (std::abs(reading - m_depth) - m_spread) * SMOOTHING;

    // At most halfway to the depth that the server skips at, so that a late packet has as much room there as an early one.
    const float least = queueLeast(tickRate);
    const float most  = static_cast<float>(queueMost(tickRate));
    m_target = std::min(least + SPREAD_MARGIN * m_spread, (least + most) / 2.0f);

    // A positive error means that this client runs ahead and must slow down. The gain corrects one command of error in the time the correction may take.
    const float error = m_depth - m_target;
    const float gain  = 1.0f / (static_cast<float>(tickRate) * (2.0f * roundTrip + SETTLE_SECONDS));
    m_drift = std::clamp(m_drift - error * gain * DRIFT_SHARE, -MAX_DILATION, MAX_DILATION);
    m_scale = 1.0f + std::clamp(m_drift - error * gain, -MAX_DILATION, MAX_DILATION);
}

} // namespace Vkm::Engine

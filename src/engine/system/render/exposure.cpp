#include "system/render/exposure.h"

#include <algorithm>

#include "base/math/damp.h"
#include "io/project/render_settings.h"

namespace Vkm::Engine::Exposure {

namespace {

constexpr float LOW_SHARE      = 0.4f;   ///< The darkest share of what is lit, left out of the average, so shade does not set the exposure.
constexpr float HIGH_SHARE     = 0.95f;  ///< The share past which the brightest is left out, so the sun and its glints do not either.
constexpr float ADAPT_BRIGHTER = 1.0f;   ///< How fast it brightens a frame grown dark: a second closes 1 - e^-rate of the gap. Slower than darkening, as an eye.
constexpr float ADAPT_DARKER   = 3.0f;   ///< How fast it darkens a frame grown bright, as ADAPT_BRIGHTER.

std::optional<float> targetStops(const uint32_t* bins, const RenderSettings& settings) {
    uint64_t lit = 0;
    for (int bin = 1; bin < BINS; ++bin) lit += bins[bin];
    if (lit == 0) return std::nullopt;

    // Each bin's count clipped to the part of it inside the window, weighted at its center.
    const double low  = static_cast<double>(lit) * LOW_SHARE;
    const double high = static_cast<double>(lit) * HIGH_SHARE;
    double below  = 0.0;
    double weight = 0.0;
    double sum    = 0.0;
    for (int bin = 1; bin < BINS; ++bin) {
        const double count  = bins[bin];
        const double inside = std::min(below + count, high) - std::max(below, low);
        below += count;
        if (inside <= 0.0) continue;
        weight += inside;
        sum    += inside * binCenter(bin);
    }
    if (weight <= 0.0) return std::nullopt;

    const float stops = KEY_LOG - static_cast<float>(sum / weight);
    const float most  = std::max(settings.exposureMinimum, settings.exposureMaximum);
    return std::clamp(stops, settings.exposureMinimum, most);
}

float adaptStops(float current, float target, float seconds) {
    const float rate  = target > current ? ADAPT_BRIGHTER : ADAPT_DARKER;
    const float share = Math::damp(rate, std::max(seconds, 0.0f));
    return current + (target - current) * share;
}

} // namespace

float Adaptation::update(const uint32_t* newest, float seconds, const RenderSettings& settings) {
    if (!settings.autoExposure) {
        m_state = State::Unread;
        return settings.exposure;
    }

    const std::optional<float> target = newest ? targetStops(newest, settings) : std::nullopt;
    if (target) m_target = *target;
    if (target && m_state != State::Adapting) {
        m_stops = m_target;
        m_state = State::Adapting;
    } else if (m_state == State::Adapting) {
        m_stops = adaptStops(m_stops, m_target, seconds);
    }
    return m_state == State::Unread ? settings.exposure : m_stops + settings.exposure;
}

} // namespace Vkm::Engine::Exposure

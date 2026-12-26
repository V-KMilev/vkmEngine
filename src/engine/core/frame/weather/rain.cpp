#include "core/frame/weather/rain.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/constants.hpp>

namespace Vkm::Engine {

namespace {

// The seconds in which each comes all but a third of the way to what the weather makes of it.
constexpr double WETS   = 6.0;
constexpr double FILLS  = 45.0;
constexpr double DRIES  = 90.0;
constexpr double DRAINS = 240.0;

constexpr float SOAKS = 0.15f;  // A rain this hard wets the ground whole, and falls from a closed cover.

float toward(float from, float to, double seconds, double rises, double sinks) {
    const double left = std::exp(-std::max(seconds, 0.0) / (to > from ? rises : sinks));
    return static_cast<float>(to + (from - to) * left);
}

} // namespace

Rain::Ground Rain::Ground::under(float fall) {
    return {glm::smoothstep(0.0f, SOAKS, fall), fall};
}

Rain::Ground Rain::Ground::after(float fall, double seconds) const {
    const Ground last = under(fall);
    return {toward(wet, last.wet, seconds, WETS, DRIES), toward(pools, last.pools, seconds, FILLS, DRAINS)};
}

float Rain::gathers(float fall) {
    const float open = 1.0f - std::min(fall / SOAKS, 1.0f);
    return 1.0f - open * open;
}

} // namespace Vkm::Engine

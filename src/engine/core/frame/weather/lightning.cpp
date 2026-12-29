#include "core/frame/weather/lightning.h"

#include <algorithm>
#include <cmath>

#include "base/math/random.h"

namespace Vkm::Engine {

namespace {

constexpr int   MOST_STROKES = 3;
constexpr float NEXT_STROKE  = 0.09f;  // The least time from one stroke to the next, in seconds.
constexpr float NEXT_VARIES  = 0.11f;  // And how much longer it may be.
constexpr float FADES        = 0.07f;  // The seconds in which a stroke fades to a third.

} // namespace

glm::vec2 Lightning::Strike::from(const glm::dvec2& eye) const {
    const glm::dvec2 away = place - eye;
    return {std::remainder(away.x, TILE), std::remainder(away.y, TILE)};
}

Lightning Lightning::at(float often, double seconds) {
    Lightning lightning;
    lightning.often = often;
    if (often <= 0.0f || seconds < 0.0) return lightning;

    const int64_t stretch = static_cast<int64_t>(seconds / APART);
    Math::Rng chance(static_cast<uint64_t>(stretch));
    if (chance.nextFloat() >= MOST * often) return lightning;

    Strike strike;
    strike.stretch = stretch;
    strike.start   = static_cast<double>(stretch) * APART + static_cast<double>(chance.nextFloat()) * (APART - LASTS - RESTS);
    strike.place.x = static_cast<double>(chance.nextFloat()) * TILE;
    strike.place.y = static_cast<double>(chance.nextFloat()) * TILE;
    strike.falls   = chance.nextBool();
    const double past = seconds - strike.start;
    if (past < 0.0 || past >= LASTS) return lightning;
    lightning.strike = strike;

    const int strokes = chance.nextInt(1, MOST_STROKES);
    float begins = 0.0f;
    float height = 1.0f;
    for (int i = 0; i < strokes; ++i) {
        const float since = static_cast<float>(past) - begins;
        if (since >= 0.0f) lightning.glow = std::max(lightning.glow, height * std::exp(-since / FADES));
        begins += NEXT_STROKE + NEXT_VARIES * chance.nextFloat();
        height = chance.nextFloat(0.5f, 1.0f);
    }
    return lightning;
}

} // namespace Vkm::Engine

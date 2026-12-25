#include "wind.h"

#include <cmath>

#include "base/math/axes.h"
#include "ecs/component/audio/audio_source.h"

using namespace Vkm::Engine;

namespace Town {

void Wind::onUpdate(float dt) {
    const float seen   = static_cast<float>(playTime());
    const float before = phaseAt(seen - dt);
    const float now    = phaseAt(seen);
    // Each gust is heard from its warning on, as its cycle comes round.
    AudioSource* gust = tryGet<AudioSource>();
    if (gust && now >= 0.0f && (before < 0.0f || now < before)) gust->playing = true;
}

glm::vec3 Wind::toward() const {
    return Math::leveled(-from);
}

float Wind::phase() const {
    return phaseAt(static_cast<float>(playTime()));
}

float Wind::phaseAt(float seen) const {
    const float since = seen - (first - warning);
    return since < 0.0f ? -1.0f : std::fmod(since, every);
}

} // namespace Town

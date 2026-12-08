#include "wind.h"

#include <cmath>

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
    const glm::vec3 level(-from.x, 0.0f, -from.z);
    const float size = glm::length(level);
    return size > 0.0f ? level / size : glm::vec3(0.0f);
}

float Wind::phase() const {
    return phaseAt(static_cast<float>(playTime()));
}

float Wind::phaseAt(float seen) const {
    const float since = seen - (first - warning);
    return since < 0.0f ? -1.0f : std::fmod(since, every);
}

} // namespace Town

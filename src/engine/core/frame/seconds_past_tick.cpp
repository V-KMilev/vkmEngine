#include "core/frame/seconds_past_tick.h"

#include "core/clock.h"

namespace Vkm::Engine {

float secondsPastTick(const Clock& clock, bool drawn) {
    if (!drawn || clock.isSimulationStill()) return 0.0f;
    return clock.fixedAlpha() * clock.fixedStep();
}

} // namespace Vkm::Engine

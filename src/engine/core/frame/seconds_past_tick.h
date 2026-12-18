#pragma once

namespace Vkm::Engine {

class Clock;

/**
 * @brief How far past its last tick the frame about to be drawn falls.
 *
 * @param clock The frame's clock.
 * @param drawn Whether frames are shown.
 * @return Seconds; zero while time stands still, and when nothing is drawn.
 */
float secondsPastTick(const Clock& clock, bool drawn);

} // namespace Vkm::Engine

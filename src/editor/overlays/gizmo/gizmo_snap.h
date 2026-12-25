#pragma once

#include <algorithm>
#include <cmath>

namespace Vkm::Engine {

/**
 * @brief The steps that a drag of the gizmo moves in, counted from where the drag began.
 *
 * Zero means no steps.
 */
struct GizmoSnap {
    float distance = 0.0f;  ///< In world units.
    float angle    = 0.0f;  ///< In radians.
    float scale    = 0.0f;  ///< 1 is the model's own size.
};

/**
 * @brief Round the distance or the angle of a drag to whole steps.
 *
 * @param traveled The distance or the angle since the drag began.
 * @param step     The step. Zero or less returns @p traveled as it is.
 * @return @p traveled rounded to the nearest multiple of @p step.
 */
inline float snapTravel(float traveled, float step) {
    if (step <= 0.0f) return traveled;
    return std::round(traveled / step) * step;
}

/**
 * @brief Round a scale that is dragged from @p start to @p dragged to whole steps from the start.
 *
 * Steps from the start keep a small scale from being rounded to zero. The result is below one step only when the start was, because a matrix with a scale of zero cannot be inverted.
 *
 * @param start   The size when the drag began, positive.
 * @param dragged The size that the drag has reached, positive.
 * @param step    The step. Zero or less returns @p dragged as it is.
 * @return The rounded size, always positive.
 */
inline float snapScale(float start, float dragged, float step) {
    if (step <= 0.0f) return dragged;
    const float snapped = start + snapTravel(dragged - start, step);
    return snapped < step && snapped < start ? std::min(start, step) : snapped;
}

} // namespace Vkm::Engine

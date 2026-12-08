/** GTAO visibility in its 8-bit channel, and the depth band by which the denoise and the upsample weigh a neighbor. One slice integrates to up to half PI, so the raw integral is stored scaled and nothing clamps it before the denoise. */

#include "constants.glsl"

const float VISIBILITY_RANGE = 0.5 * PI;  ///< The most that one slice integrates to.

float encodeVisibility(float visibility) { return visibility / VISIBILITY_RANGE; }
float decodeVisibility(float stored)     { return stored * VISIBILITY_RANGE; }

/// How far off a depth, as a share of it, a neighbor's result stops counting.
const float DEPTH_TOLERANCE = 0.02;

/// How far off view depth @p z another may lie and still count.
float depthBand(float z) { return max(z * DEPTH_TOLERANCE, 1e-4); }

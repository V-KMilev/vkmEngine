/** The swell drawn on its cascades' grids at the frame's moment and transformed to the water's movement (Tessendorf 2001): SwellMoment's statement term for term, so that the swell gameplay floats things on is the one drawn. A cascade's spectrum is the CPU's, its grid SWELL_FIELD square, a texel two lines' worth. */

#define SWELL_ACCESS
#include "waves.glsl"

#define FFT_SIZE  SWELL_FIELD
#define FFT_LINES 2
#include "../wave_fft.glsl"

/// Each cascade's spectrum, a texel a grid point: xy Tessendorf's h0, z whole turns a loop.
layout(std430, binding = SSBO_SWELL_SPECTRUM) readonly buffer SwellSpectrum {
    vec4 b_spectrum[];
};

/// @p a times i.
vec2 swellTurned(vec2 a) {
    return vec2(-a.y, a.x);
}

/// Two real fields' spectra as one complex one: @p first + i @p second.
vec2 swellPacked(vec2 first, vec2 second) {
    return first + swellTurned(second);
}

/** The samples of its pixel an instance covers as the eye's draw fades it: the level fading in takes exactly the samples the other gives up. Under MSAA the resolve averages them into a cross-fade; at one sample a fade thins the pixels. */
#include "noise.glsl"

/// The samples the instance faded by @p fade covers, as gl_SampleMask[0] takes them; all for zero.
int fadeMask(uint fade) {
    if (fade == 0u) return -1;
    const bool  fadesIn = (fade & INSTANCE_FADES_IN) != 0u;
    const uint  step    = (fade >> INSTANCE_OBJECT_BITS) & (INSTANCE_FADE_STEPS - 1u);
    const float given   = float(step) / float(INSTANCE_FADE_STEPS) * float(gl_NumSamples);
    const float dither  = effectNoise(gl_FragCoord.xy, NOISE_FADE);
    int mask = 0;
    for (int s = 0; s < gl_NumSamples; ++s) {
        if ((float(s) + dither < given) == fadesIn) mask |= 1 << s;
    }
    return mask;
}

/// Covers only the samples fadeMask gives the instance faded by @p fade; a fragment with none is discarded, as a single-sample target ignores gl_SampleMask.
void fadeCover(uint fade) {
    const int mask = fadeMask(fade);
    if (mask == 0) discard;
    gl_SampleMask[0] = mask;
}

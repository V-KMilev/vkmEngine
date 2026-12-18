/// Interleaved gradient noise (Jimenez 2014), in 0..1.
float interleavedGradientNoise(vec2 p) {
    return fract(52.9829189 * fract(0.06711056 * p.x + 0.00583715 * p.y));
}

/// One per effect, so that no two effects draw the same grain.
const int NOISE_GTAO   = 1;
const int NOISE_DITHER = 2;
const int NOISE_SHADOW = 3;
const int NOISE_FADE   = 4;

/// The noise of @p effect: the pattern offset by Jimenez's step per effect.
float effectNoise(vec2 p, int effect) {
    return interleavedGradientNoise(p + 5.588238 * float(effect));
}

/// Display-encoded @p c at window pixel @p p, dithered for an 8-bit window by triangular noise of one step either way (Gjol).
vec3 displayDither(vec3 c, vec2 p) {
    float n = effectNoise(p, NOISE_DITHER) * 2.0 - 1.0;
    n = sign(n) * (1.0 - sqrt(1.0 - abs(n)));
    return clamp(c + n / 255.0, 0.0, 1.0);
}

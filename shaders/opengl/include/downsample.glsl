/** Jimenez's 13-tap bloom downsample, in five overlapping 2x2 groups. Reads level 0 of src, so the source is bound alone. */

#include "color.glsl"

/// A scene texel as it enters a chain: no NaN, no infinity, nothing below zero.
vec3 chainEntry(vec3 c) {
    return any(isnan(c)) || any(isinf(c)) ? vec3(0.0) : max(c, vec3(0.0));
}

struct DownsampleGroups {
    vec3 g[5];
};

DownsampleGroups downsampleGroups(sampler2D src, vec2 uv) {
    const vec2 texel = 1.0 / vec2(textureSize(src, 0));
    const float x = texel.x;
    const float y = texel.y;

    const vec3 a = textureLod(src, uv + vec2(-2.0 * x,  2.0 * y), 0.0).rgb;
    const vec3 b = textureLod(src, uv + vec2( 0.0,      2.0 * y), 0.0).rgb;
    const vec3 c = textureLod(src, uv + vec2( 2.0 * x,  2.0 * y), 0.0).rgb;
    const vec3 d = textureLod(src, uv + vec2(-2.0 * x,  0.0),     0.0).rgb;
    const vec3 e = textureLod(src, uv,                            0.0).rgb;
    const vec3 f = textureLod(src, uv + vec2( 2.0 * x,  0.0),     0.0).rgb;
    const vec3 g = textureLod(src, uv + vec2(-2.0 * x, -2.0 * y), 0.0).rgb;
    const vec3 h = textureLod(src, uv + vec2( 0.0,     -2.0 * y), 0.0).rgb;
    const vec3 i = textureLod(src, uv + vec2( 2.0 * x, -2.0 * y), 0.0).rgb;
    const vec3 j = textureLod(src, uv + vec2(-x,  y), 0.0).rgb;
    const vec3 k = textureLod(src, uv + vec2( x,  y), 0.0).rgb;
    const vec3 l = textureLod(src, uv + vec2(-x, -y), 0.0).rgb;
    const vec3 m = textureLod(src, uv + vec2( x, -y), 0.0).rgb;

    DownsampleGroups out_;
    out_.g[0] = (a + b + d + e) * 0.25;
    out_.g[1] = (b + c + e + f) * 0.25;
    out_.g[2] = (d + e + g + h) * 0.25;
    out_.g[3] = (e + f + h + i) * 0.25;
    out_.g[4] = (j + k + l + m) * 0.25;
    return out_;
}

/// The center group weighs half, the four corners an eighth each.
vec3 downsample13(DownsampleGroups t) {
    return t.g[4] * 0.5 + (t.g[0] + t.g[1] + t.g[2] + t.g[3]) * 0.125;
}

/// The groups at the filter's weights, each divided by its brightness as the frame shows it (1 + luma x @p exposure), so that one firefly does not carry into every level below. @p exposure is 2^stops.
vec3 karisAverage(DownsampleGroups t, float exposure) {
    const float filterWeight[5] = float[5](0.125, 0.125, 0.125, 0.125, 0.5);
    vec3  sum    = vec3(0.0);
    float weight = 0.0;
    for (int n = 0; n < 5; ++n) {
        const vec3  g = chainEntry(t.g[n]);
        const float w = filterWeight[n] / (1.0 + luma(g) * exposure);
        sum    += g * w;
        weight += w;
    }
    return sum / weight;
}

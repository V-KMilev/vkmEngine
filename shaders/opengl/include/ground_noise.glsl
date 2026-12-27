/** Smooth noise over the ground, by which the weather lies on it here and not there. */

#include "tiling_noise.glsl"

/// At @p p, in cells: x its height, 0 to 1, and yz how much that climbs in a cell along each axis; @p field picks another one.
vec3 groundRelief(vec2 p, int field) {
    const ivec2 i = ivec2(floor(p));
    const vec2  f = fract(p);
    const vec2  u = f * f * (3.0 - 2.0 * f);
    const float a = noiseHash(ivec3(i, field));
    const float b = noiseHash(ivec3(i + ivec2(1, 0), field));
    const float c = noiseHash(ivec3(i + ivec2(0, 1), field));
    const float d = noiseHash(ivec3(i + ivec2(1, 1), field));
    const vec2  slope = 6.0 * f * (1.0 - f) * vec2(mix(b - a, d - c, u.y), mix(c - a, d - b, u.x));
    return vec3(mix(mix(a, b, u.x), mix(c, d, u.x), u.y), slope);
}

/// At @p p, in cells: how much a grain climbs in a cell along X and Z. Light from the side shows no line of its cells, as it does in groundRelief(), which lies level on each.
vec2 groundGrain(vec2 p, int field) {
    const ivec2 i  = ivec2(floor(p));
    const vec2  f  = fract(p);
    const vec2  u  = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    const vec2  du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    const vec2  a  = 2.0 * noiseHash3(ivec3(i, field)).xy - 1.0;
    const vec2  b  = 2.0 * noiseHash3(ivec3(i + ivec2(1, 0), field)).xy - 1.0;
    const vec2  c  = 2.0 * noiseHash3(ivec3(i + ivec2(0, 1), field)).xy - 1.0;
    const vec2  d  = 2.0 * noiseHash3(ivec3(i + ivec2(1, 1), field)).xy - 1.0;
    const float ha = dot(a, f);
    const float hb = dot(b, f - vec2(1.0, 0.0));
    const float hc = dot(c, f - vec2(0.0, 1.0));
    const float hd = dot(d, f - 1.0);
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y) + du * (u.yx * (ha - hb - hc + hd) + vec2(hb, hc) - ha);
}

float groundNoise(vec2 p, int field) {
    return groundRelief(p, field).x;
}

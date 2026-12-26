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

float groundNoise(vec2 p, int field) {
    return groundRelief(p, field).x;
}

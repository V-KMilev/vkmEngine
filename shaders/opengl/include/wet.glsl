/** What the rain leaves on a surface: it darkens and smooths what lies open to the sky, stands in puddles on level ground, and draws rings on them. It needs surface.glsl and open_sky.glsl first. */

#include "rain_rings.glsl"

const float WALL_OFFSET  = 0.3;   ///< How far before a wall its share of the rain is read, in meters: over the wall itself the map holds its top.
const float FIXED_WITHIN = 0.15;  ///< A point is the ground itself, and no mover on it, while it lies this near the map's height, in meters.

const float RING_SLOPE   = 0.2;   ///< How steep the water of a downpour stands, on the average.

/// The share of the ground on which crowns stand upright: x in a shower, y what a cloudburst adds, whose large drops beat the film itself to spray.
const vec2 CROWNS = vec2(0.0045, 0.030);

/// Open soil and grass (a layered material) drink part of the rain, where stone carries all of it.
#ifdef LAYERED
const float DRINKS = 1.0;
#else
const float DRINKS = 0.0;
#endif

/// Smooth noise over the ground at @p p, in cells, 0 to 1; @p field picks another one.
float groundNoise(vec2 p, int field) {
    const ivec2 i = ivec2(floor(p));
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    const float a = noiseHash(ivec3(i, field));
    const float b = noiseHash(ivec3(i + ivec2(1, 0), field));
    const float c = noiseHash(ivec3(i + ivec2(0, 1), field));
    const float d = noiseHash(ivec3(i + ivec2(1, 1), field));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

/// Wets the surface @p s of normal @p N at @p p, on geometry that faces @p Ng, by the share of the rain that reaches it.
void wetSurface(inout Surface s, inout vec3 N, vec3 p, vec3 Ng) {
    const vec3  before = p + vec3(Ng.x, 0.0, Ng.z) * WALL_OFFSET;
    const float facing = mix(0.4, 1.0, smoothstep(0.0, 0.7, Ng.y)) * smoothstep(-0.5, -0.1, Ng.y);
    const float open   = openToSky(before) * facing;
    if (open <= 0.0) return;
    float wet = u_weather.rain.y * open;

    // Level ground holds water: first its joints and hollows, then its low places.
    const float stands = standsOut(s, N, Ng) - 0.75;
    const float level  = smoothstep(0.985, 0.997, Ng.y) * open;
    float pool   = 0.0;
    float height = 0.5 + 0.5 * stands;
    if (holds && level > 0.0) {
        // Bent by a slower noise, or the noise's own grid shows in the shores.
        const vec2  bent   = p.xz + 1.6 * vec2(groundNoise(p.xz * 0.37, 4), groundNoise(p.xz * 0.37, 5));
        const float ground = 0.46 * groundNoise(bent * 0.21, 1) + 0.34 * groundNoise(bent * 0.63, 2) + 0.20 * groundNoise(bent * 1.9, 3);
        const float stone  = clamp(s.ao, 0.0, 1.0) - 0.8 * clamp(1.0 - dot(N, Ng), 0.0, 1.0);
        const float height = ground + 0.22 * (stone - 0.75);
        const float water  = (mix(0.15, 0.49, u_weather.rain.z) - 0.09 * DRINKS) * level;
        pool = smoothstep(0.0, 0.045, water - height);
        wet  = max(wet, smoothstep(-0.14, 0.0, water - height) * u_weather.rain.y);
    }

    // What is high gets wet last and dries first, so the ground dries in patches.
    const float needs = 0.75 * smoothstep(0.2, 0.8, height);
    const float wet   = max(facing * smoothstep(needs, needs + 0.25, ground * open), pool);
    if (wet <= 0.0) return vec2(0.0);

    // Water that a porous thing soaks up darkens it (Lagarde 2013); a leaf soaks up little.
    const bool  leaf   = isLeaf();
    const float porous = clamp((s.roughness - 0.45) / 0.4, 0.0, 1.0) * (1.0 - s.metallic) * (leaf ? 0.3 : 1.0);
    // The film on what faces up is whole and mirrors what is near. From a wall it runs off, and from a leaf, which stay too rough to be traced (SSR_MAX_ROUGHNESS).
    const float whole = smoothstep(0.6, 0.95, Ng.y) * (1.0 - 0.5 * DRINKS) * (leaf ? 0.0 : 1.0);
    const float film  = min(s.roughness, mix(max(0.6 * s.roughness, SSR_MAX_ROUGHNESS), 0.08 + 0.12 * s.roughness, whole));
    s.albedo   *= mix(1.0, mix(1.0, 0.5, porous), wet);
    s.roughness = mix(s.roughness, film, wet);
    // The film lies over the grain of the stone and rounds it.
    N = normalize(mix(N, Ng, 0.55 * wet * whole * u_weather.rain.x));
    vec2 fineSlope = vec2(0.0);
    if (pool > 0.0) {
        N            = normalize(mix(N, vec3(0.0, 1.0, 0.0), pool));
        s.roughness  = mix(s.roughness, 0.04, pool);
        s.metallic  *= 1.0 - pool;
        s.ao         = mix(s.ao, 1.0, pool);
        s.clearcoat *= 1.0 - pool;
        fineSlope.x  = layRings(s, N, p, Ng, pool);
        fineSlope.y  = length(vec2(fineSlope.x, STILL_SLOPE * (1.0 - u_weather.rain.x) * pool));
    }
    coverWithFroth(s, whole * open * facing * frothAt(p, Ng));
    return fineSlope;
}

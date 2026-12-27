/** What the rain leaves on a surface: it darkens and smooths what lies open to the sky, stands in puddles on level ground, and draws rings on them. A part of weathered.glsl. */

#include "rain_rings.glsl"

const float RING_SLOPE  = 0.2;   ///< How steep the water of a downpour stands, on the average.
const float STILL_SLOPE = 0.15;  ///< Over how steep a skin water that no rain falls on spreads a lamp's light, or a fire would lie in a puddle as a hard white ball. The sun glints in it.

/// The share of the ground on which crowns stand upright: x in a shower, y what a cloudburst adds, whose large drops beat the film itself to spray.
const vec2 CROWNS = vec2(0.0045, 0.030);

/// Open soil and grass (a layered material) drink part of the rain, where stone carries all of it.
#ifdef LAYERED
const float DRINKS = 1.0;
#else
const float DRINKS = 0.0;
#endif

/// The share of the picture that the crowns of the drops which land take at @p p, on ground that faces @p Ng, past where each is drawn by itself (GLWeatherPass).
float frothAt(vec3 p, vec3 Ng) {
    const float away  = length(p.xz - u_camera.cameraPosition.xz);
    const float rain  = u_weather.rain.x;
    const float stand = dot(CROWNS, vec2(rain, rain * rain * rain)) / max(dot(toViewer(p), Ng), 0.02);
    return (1.0 - exp(-stand)) * smoothstep(0.2 * SPLASH_BOX, 0.7 * SPLASH_BOX, away);
}

/// Lays the rings of raindrops on the level water @p s of normal @p N at @p p, which faces @p Ng, as far as the rain @p reaches it. Returns the slope of those too fine to be seen, over which a light spreads.
float layRings(inout Surface s, inout vec3 N, vec3 p, vec3 Ng, float reaches) {
    const float seen  = wavesSeen(p, Ng, RING_WIDTH);
    const vec2  slope = reaches * rainOnWater(p, Ng);
    N = normalize(N - vec3(slope.x, 0.0, slope.y));
    // Rings too fine to be seen roughen the water instead, or a lamp's light would lie in it as a hard ball.
    s.roughness += reaches * mix(0.13, 0.07, seen) * u_weather.rain.x;
    return reaches * RING_SLOPE * u_weather.rain.x * (1.0 - seen);
}

void coverWithFroth(inout Surface s, float froth) {
    s.albedo    = mix(s.albedo, vec3(0.75), froth);
    s.roughness = mix(s.roughness, 0.6, froth);
}

const float RAIN_DRIVEN = 8.0;  ///< So strong a wind drives the rain in under a cover as far as snow is blown, in m/s.

/// How much of the rain reaches the surface at @p p, which faces @p Ng: 1 in the open, at the foot of a wall too, and on the ground under a cover what the wind brings in.
float rainReaches(vec3 p, vec3 Ng) {
    const float open = surfaceOpenToSky(p, Ng);
    if (open >= 1.0 || Ng.y < 0.5) return open;
    return max(open, snowBlown(p, min(u_weather.wind.z / RAIN_DRIVEN, 1.0)));
}

/// Wets the surface @p s of normal @p N at @p p, on geometry that faces @p Ng, where open ground is as wet as @p ground. Puddles stand on it where it @p holds them. Returns the slope over which a light spreads as the water is too fine to be seen: x the sun's, y a lamp's.
vec2 wetSurface(inout Surface s, inout vec3 N, vec3 p, vec3 Ng, float ground, bool holds) {
    const float facing = mix(0.4, 1.0, smoothstep(0.0, 0.7, Ng.y)) * smoothstep(-0.5, -0.1, Ng.y);
    if (ground * facing <= 0.0) return vec2(0.0);
    const float open = rainReaches(p, Ng);
    if (open <= 0.0) return vec2(0.0);

    // Level ground holds water: first its joints and hollows, then its low places.
    const float stands = standsOut(s, N, Ng) - 0.75;
    const float level  = smoothstep(0.985, 0.997, Ng.y) * open;
    float pool   = 0.0;
    float height = 0.5 + 0.5 * stands;
    if (holds && level > 0.0) {
        // Bent by a slower noise, or the noise's own grid shows in the shores.
        const vec2 bent = p.xz + 1.6 * vec2(groundNoise(p.xz * 0.37, 4), groundNoise(p.xz * 0.37, 5));
        height = 0.46 * groundNoise(bent * 0.21, 1) + 0.34 * groundNoise(bent * 0.63, 2) + 0.20 * groundNoise(bent * 1.9, 3) + 0.22 * stands;
        const float water = (mix(0.15, 0.60, u_weather.rain.z) - 0.26 * DRINKS) * level;
        // Stone ends at the water's edge; soil turns to mud before it.
        pool = smoothstep(0.0, mix(0.045, 0.22, DRINKS), water - height);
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

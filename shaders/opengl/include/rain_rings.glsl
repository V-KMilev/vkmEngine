/** The rings that raindrops draw on water, from the time alone. It needs camera.glsl first. */

#include "weather.glsl"
#include "ground_noise.glsl"

const float RING_WIDTH = 0.011;  ///< Of a ring's wave, in meters.
const float RINGS_SEEN = 0.035;  ///< Of the widest wave that a ring far off is drawn with, in meters.
const float RING_STEEP = 1.6;    ///< How steep the ring of a large drop begins. Its wave reaches 0.8 of that.
const float CHOP_WIDTH = 0.045;  ///< Of a bump of the water between them, in meters.
const float CHOP_SLOPE = 0.07;   ///< How steep they are, in a downpour.
const float CHOP_TURN  = 2.0;    ///< How long the bumps take to come round, in seconds: a whole share of the clock of the rings.

/// How wide a pixel is on the surface at @p p of normal @p n, in meters.
float surfaceFootprint(vec3 p, vec3 n) {
    return pixelAt(viewDepthOf(p)) / max(abs(dot(toViewer(p), n)), 0.08);
}

/// How far the picture is fine enough at @p p, on water of normal @p n, to show waves @p width meters wide: 1 near the eye, 0 where a pixel is wider than one.
float wavesSeen(vec3 p, vec3 n, float width) {
    return 1.0 - smoothstep(0.35 * width, 1.6 * width, surfaceFootprint(p, n));
}

/// The slope of the rings that drops draw on level water at @p p, of waves @p width meters wide.
vec2 rainRings(vec3 p, float width) {
    vec2 slope = vec2(0.0);
    for (int field = 0; field < 3; ++field) {
        const float cell  = 0.23 + 0.09 * float(field);
        const vec2  grid  = p.xz / cell + float(field) * vec2(0.37, 0.71);
        const ivec2 at    = ivec2(floor(grid));
        // 1.75, 1.5 and 1.25 lives a second, whole numbers of which fit the clock (RING_CLOCK of gl_weather.cpp).
        const float lives = u_weather.rain.w * (1.75 - 0.25 * float(field)) + noiseHash(ivec3(at, 40 + field));
        const vec3  drop  = noiseHash3(ivec3(at, 50 + field + 8 * int(floor(lives))));
        if (drop.z > 0.15 + 0.85 * u_weather.rain.x) continue;
        const float age    = fract(lives);
        const float strong = noiseHash(ivec3(at, 60 + field + 8 * int(floor(lives))));
        const vec2  to     = (fract(grid) - mix(vec2(0.42), vec2(0.58), drop.xy)) * cell;
        const float away   = length(to);
        const float x      = (away - age * 0.4 * cell) / width;
        slope += to / max(away, 1e-4) * (sin(2.4 * x) * exp(-0.35 * x * x) * (1.0 - age) * (1.0 - age) * mix(0.15, 1.0, strong * strong));
    }
    return RING_STEEP * slope;
}

/// The slope of the restless water between the rings, which all the older ones left.
vec2 rainChop(vec3 p) {
    const float turn  = 2.0 * PI * fract(u_weather.rain.w / CHOP_TURN);
    const vec2  slope = groundRelief(p.xz / CHOP_WIDTH + vec2(cos(turn), sin(turn)), 47).yz + groundRelief(p.zx / CHOP_WIDTH - vec2(sin(turn), cos(turn)), 48).zy;
    return CHOP_SLOPE * u_weather.rain.x * slope;
}

/// The slope that drops give level water of normal @p n at @p p, as far as the picture is fine enough to show it.
vec2 rainOnWater(vec3 p, vec3 n) {
    if (u_weather.rain.x <= 0.0) return vec2(0.0);
    // Two pixels to a wave, as the picture shows none finer. The wider wave is flatter, so that it scatters as much light.
    const float width = max(RING_WIDTH, 0.8 * surfaceFootprint(p, n));
    const float rings = wavesSeen(p, n, RINGS_SEEN) * sqrt(RING_WIDTH / width);
    const float chop  = wavesSeen(p, n, CHOP_WIDTH);
    vec2 slope = vec2(0.0);
    if (rings > 0.0) slope += rings * rainRings(p, width);
    if (chop > 0.0)  slope += chop * rainChop(p);
    return slope;
}

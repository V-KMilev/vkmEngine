/** The snow that lies on a surface: in joints, in hollows and in patches first, then over all that faces up. A part of weathered.glsl. */

#define SNOW_GROUND_ACCESS readonly
#include "snow_ground.glsl"

const vec3  SNOW_COLOR     = vec3(0.86, 0.89, 0.93);
const float SNOW_ROUGHNESS = 0.80;
const float SNOW_ON_LEAVES = 0.65;  ///< How far it covers a leaf or a blade at the most.
const float SNOW_HOLLOWS   = 0.50;  ///< How much less light the deepest hollow between its heaps gets.

const vec2 SNOW_LIES = vec2(0.35, 0.80);  ///< How far what it lies on faces up, where it holds none and where it holds all.

/// Four sizes of its heaps, from drifts to grain: how many lie on a meter, and how high they are, in meters.
const vec4 SNOW_HEAPS  = vec4(0.45, 2.1, 17.0, 110.0);
const vec4 SNOW_HEIGHT = vec4(0.32, 0.085, 0.004, 0.0010);

const float SNOW_UNDER = 0.30;  ///< What lies no farther than this under the top of its place lies on it, in the open: the map draws what stands far off with less detail, in meters.
const float SNOW_BLOWS = 0.80;  ///< What is blown in under a cover lies no higher than this over the ground there, in meters.

struct Snow {
    float covers;  ///< 0 for none to 1.
    vec3  N;       ///< Of its own surface.
    float ao;      ///< How open its hollows lie to the sky.
};

const Snow NO_SNOW = Snow(0.0, vec3(0.0, 1.0, 0.0), 1.0);

/// Its heaps at @p p, on geometry that faces @p Ng: x where it comes last, 0 to 1, and yz how steep they are along X and Z. Those finer than a pixel are taken as their mean, and so are all on a side, as they rise straight up.
vec3 snowHeaps(vec3 p, vec3 Ng) {
    const vec4 seen  = max(Ng.y, 0.0) * (1.0 - smoothstep(vec4(0.4), vec4(1.5), surfaceFootprint(p, Ng) * SNOW_HEAPS));
    const vec4 steep = SNOW_HEAPS * SNOW_HEIGHT;
    vec3 heaps = vec3(0.5, 0.0, 0.0);
    vec2 bend  = vec2(0.0);
    if (seen.x > 0.0) {
        const vec3 wide = seen.x * groundRelief(SNOW_HEAPS.x * p.xz, 6);
        bend   = wide.yz;
        heaps += vec3(0.65 * (wide.x - 0.5 * seen.x), steep.x * wide.yz);
    }
    if (seen.y > 0.0) {
        const vec3 near = seen.y * groundRelief(SNOW_HEAPS.y * p.xz + bend, 7);
        heaps += vec3(0.35 * (near.x - 0.5 * seen.y), steep.y * near.yz);
    }
    if (seen.z > 0.0) heaps.yz += steep.z * seen.z * groundGrain(SNOW_HEAPS.z * p.xz, 8);
    if (seen.w > 0.0) heaps.yz += steep.w * seen.w * groundGrain(SNOW_HEAPS.w * p.xz, 13);
    return heaps;
}

/// Snow that @p covers so much of a surface that faces @p Ng. It lies deepest where it lay first, so its own surface falls toward where it came last.
Snow snowOf(float covers, vec3 heaps, vec3 Ng) {
    return Snow(covers, normalize(Ng + vec3(heaps.y, 0.0, heaps.z)), 1.0 - SNOW_HOLLOWS * heaps.x);
}

/// The share of what fell that lies at @p p: all of it in the open, less the farther in under a cover, and none indoors. The wind @p drives in this share of what snow is blown in there.
float snowReaches(vec3 p, float drives) {
    const vec2 away = abs(p.xz - u_camera.cameraPosition.xz);
    if (u_weather.snow.y <= 0.0 || max(away.x, away.y) > SNOW_GROUND_REACH) return openToSky(p);
    const vec2  grid = p.xz / SNOW_TEXEL - 0.5;
    const vec2  f    = fract(grid);
    bool  known = false;
    float lies  = 0.0;
    float all   = 0.0;
    for (int i = 0; i < 4; ++i) {
        const ivec2 to = ivec2(i & 1, i >> 1);
        const SnowGround there = b_snowGround[snowGroundIndex(ivec2(floor(grid)) + to)];
        // What stands higher than all that the map holds there, by more than the width of a texel, moves or is too narrow for it. A leaf keeps its snow at any height.
        if (there.top <= SNOW_NONE || (!isLeaf() && p.y > there.top + SNOW_TEXEL)) continue;
        known = true;
        const bool open = p.y > there.top - SNOW_UNDER;
        // Inside of a wall there is no ground, and what lies beside it says how far the snow goes.
        if (!open && there.low <= SNOW_NONE) continue;
        const vec2  w     = mix(1.0 - f, f, vec2(to));
        const float share = open ? 1.0 : drives * snowShares(there).z * (1.0 - smoothstep(0.5 * SNOW_BLOWS, SNOW_BLOWS, abs(p.y - there.low)));
        lies += w.x * w.y * share;
        all  += w.x * w.y;
    }
    if (!known) return openToSky(p);
    return all > 0.0 ? lies / all : 0.0;
}

/// How far the snow that is blown in as far as @p p covers the ground there: whole near the edge of what keeps it off. @p drives is as in snowReaches.
float snowBlown(vec3 p, float drives) {
    return min(snowReaches(p, drives) / SNOW_THINS, 1.0);
}

/// The snow on the surface @p s of normal @p N at @p p, on geometry that faces @p Ng.
Snow snowOn(Surface s, vec3 N, vec3 p, vec3 Ng) {
    float lies = 1.25 * u_weather.snow.x * smoothstep(SNOW_LIES.x, SNOW_LIES.y, mix(Ng.y, N.y, 0.5));
    if (lies <= 0.0) return NO_SNOW;
    lies *= snowBlown(p, 1.0);
    if (lies <= 0.0) return NO_SNOW;
    const vec3  heaps = snowHeaps(p, Ng);
    const float needs = clamp(heaps.x + 0.5 * (standsOut(s, N, Ng) - 0.75), 0.0, 1.0);
    return snowOf(smoothstep(needs, needs + 0.25, lies), heaps, Ng);
}

/// Lays @p snow on the surface @p s of normal @p N. It buries what is under it, relief and gloss too.
void coverIn(Snow snow, inout Surface s, inout vec3 N) {
    const float covers = snow.covers * (isLeaf() ? SNOW_ON_LEAVES : 1.0);
    N = normalize(mix(N, snow.N, 0.85 * covers));
    s.albedo        = mix(s.albedo, SNOW_COLOR, covers);
    s.roughness     = mix(s.roughness, SNOW_ROUGHNESS, covers);
    s.ao            = mix(s.ao, snow.ao, covers);
    s.metallic     *= 1.0 - covers;
    s.emission     *= 1.0 - covers;
    s.clearcoat    *= 1.0 - covers;
    s.transmission *= 1.0 - covers;
}

#ifdef DEEP_SNOW
#include "snow_tracks.glsl"

const float TRACKS_STEEPEST = 4.0;   ///< The side of a track is shaded as no steeper.
const float TRACKS_DARK     = 0.65;  ///< How much less of the sky the foot of one sees, where the snow is deep.

/// The surface @p s of normal @p N of the snow that lies deep (snow_surface.glsl), at @p p, @p lies meters over the ground.
void snowItself(inout Surface s, inout vec3 N, vec3 p, vec3 Ng, float lies) {
    vec3 heaps = snowHeaps(p, Ng);
    const float sink    = tracksSink(max(lies, 0.0));
    const vec3  pressed = pressedAt(p, lies);
    const vec2  falls   = sink * pressed.yz;
    heaps.yz += falls * min(1.0, TRACKS_STEEPEST / max(length(falls), 1e-4));
    Snow snow = snowOf(1.0, heaps, Ng);
    snow.ao *= 1.0 - TRACKS_DARK * pressed.x * smoothstep(0.0, 0.25, sink);
    coverIn(snow, s, N);
}
#endif

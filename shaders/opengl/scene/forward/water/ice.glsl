/** The ice on a water that is frozen over (IcedWater, core/frame/water/iced_water.h). It needs surface.glsl and open_sky.glsl first. */

#include "weathered.glsl"

const vec3  ICE_CLEAR       = vec3(0.045, 0.085, 0.100);  ///< Its color where the dark water shows through,
const vec3  ICE_WHITE       = vec3(0.620, 0.710, 0.770);  ///< and where frost, air or a crack is in it.
const float ICE_CLEAR_ROUGH = 0.07;
const float ICE_WHITE_ROUGH = 0.45;

/// It closes from many places: how many of them lie on a meter, large and small, and over how much of its growth the edge of one is soft.
const vec2  ICE_PATCHES = vec2(0.45, 2.30);
const float ICE_EDGE    = 0.06;

/// Cracks part it into plates, large ones and small in them: how many plates lie on a meter, how wide a crack is, in meters, and what share of the lines between two plates is one.
const vec2  ICE_PLATES      = vec2(0.21, 0.85);
const vec2  ICE_CRACK_WIDTH = vec2(0.012, 0.005);
const vec2  ICE_CRACKED     = vec2(0.90, 0.45);
const float ICE_CRACK_BENDS = 0.20;  ///< How far a crack strays from a straight line, in plates.
const float ICE_CRACK_DEEP  = 0.22;  ///< Each goes down into the ice like a sheet, so deep at the most, in meters.

const vec2  ICE_GRAINS = vec2(19.0, 57.0);  ///< Of the finest of its frost, how many lie on a meter; those finer than a pixel are taken as their mean.
const float ICE_SWELLS = 0.012;  ///< How steep its own surface is, for it freezes in swells.
const float ICE_SWEPT  = 0.62;   ///< The wind leaves snow on so much of it at the most.

/// Where the plate of cell @p cell has its middle, in cells.
vec2 icePlate(ivec2 cell, int set) {
    return vec2(cell) + vec2(noiseHash(ivec3(cell, 70 + set)), noiseHash(ivec3(cell, 72 + set)));
}

/// How white the cracks of set @p set make the ice at @p p, which is @p wide meters across, where the eye's ray goes @p sinks sideways on its way through it.
float iceCrack(vec2 p, vec2 sinks, int set, float wide) {
    const float plates = ICE_PLATES[set];
    const vec2  bends  = vec2(groundNoise(1.7 * plates * p, 74), groundNoise(1.7 * plates * p, 75)) - 0.5;
    const vec2  q      = plates * p + ICE_CRACK_BENDS * bends;
    const ivec2 cell   = ivec2(floor(q));
    ivec2 own   = cell;
    vec2  inOwn = vec2(1e3);
    for (int i = 0; i < 9; ++i) {
        const ivec2 at  = cell + ivec2(i % 3, i / 3) - 1;
        const vec2  mid = icePlate(at, set);
        if (dot(mid - q, mid - q) >= dot(inOwn - q, inOwn - q)) continue;
        own   = at;
        inOwn = mid;
    }

    const float width = ICE_CRACK_WIDTH[set];
    const float deep  = groundNoise(2.3 * p, 76);
    float white = 0.0;
    for (int i = 0; i < 9; ++i) {
        const ivec2 at = cell + ivec2(i % 3, i / 3) - 1;
        if (at == own || noiseHash(ivec3(at + own, 78 + set)) > ICE_CRACKED[set]) continue;
        const vec2  mid   = icePlate(at, set);
        const vec2  over  = normalize(mid - inOwn);
        const float away  = dot(0.5 * (mid + inOwn) - q, over) / plates;
        const float nears = dot(sinks, over);
        const float line  = width / (width + wide) * (1.0 - smoothstep(0.25 * (width + wide), 0.5 * (width + wide), away));
        const float down  = nears > 1e-4 ? away / (nears * deep) : 1.0;
        white = max(white, max(line, 0.45 * (1.0 - smoothstep(0.0, 1.0, down))));
    }
    return white;
}

/// How white the cracks at @p p make ice that is frozen as far as @p frozen, 0 to 1, down to where the eye sees them. Only a whole sheet cracks, so they come as it closes.
float iceCracks(vec3 p, vec3 Ng, float frozen) {
    const float cracked = smoothstep(0.8 * ICE_CLOSED, 1.2 * ICE_CLOSED, frozen);
    if (cracked <= 0.0) return 0.0;
    const float wide  = surfaceFootprint(p, Ng);
    const vec3  into  = refract(-toViewer(p), Ng, 1.0 / 1.31);
    const vec2  sinks = ICE_CRACK_DEEP * into.xz / max(-into.y, 0.2);
    return cracked * max(iceCrack(p.xz, sinks, 0, wide), 0.7 * iceCrack(p.xz, 0.5 * sinks, 1, wide));
}

/// How far ice covers the water at @p p which is frozen as far as @p frozen: in patches that grow into one.
float iceCovers(vec2 p, float frozen) {
    if (frozen >= ICE_CLOSED) return 1.0;
    // The noise crowds round its middle: spread out, as much of the water stays open as is not frozen yet. The first place freezes at ICE_EDGE, so that none is there at once.
    const float last = mix(ICE_EDGE, 1.0, smoothstep(0.15, 0.85, 0.65 * groundNoise(ICE_PATCHES.x * p, 60) + 0.35 * groundNoise(ICE_PATCHES.y * p, 61)));
    return smoothstep(last - ICE_EDGE, last, frozen / ICE_CLOSED);
}

/// Lays ice on water of surface @p s and normal @p N at @p p, on geometry that faces @p Ng, with the snow that the wind left on it. @p covers is iceCovers.
void layIce(inout Surface s, inout vec3 N, vec3 p, vec3 Ng, float frozen, float covers) {
    const float thick  = smoothstep(ICE_CLOSED, 1.0, frozen);
    const float open   = u_weather.rain.y + u_weather.snow.x > 0.0 ? openToSky(p) : 0.0;
    const float soaked = u_weather.rain.y * open;  // Water fills the frost, lets the light through and lies smooth on it.
    const vec2  grains = 1.0 - smoothstep(vec2(0.4), vec2(1.5), surfaceFootprint(p, Ng) * ICE_GRAINS);
    const vec2  grain  = mix(vec2(0.5), vec2(groundNoise(ICE_GRAINS.x * p.xz, 66), groundNoise(ICE_GRAINS.y * p.xz, 68)), grains);
    const float clouds = 0.44 * groundNoise(0.33 * p.xz, 62) + 0.26 * groundNoise(1.7 * p.xz, 63) + 0.14 * groundNoise(6.1 * p.xz, 67) + dot(vec2(0.09, 0.07), grain);
    const float frost  = smoothstep(mix(0.62, 0.42, thick), mix(0.72, 0.54, thick), clouds) * (1.0 - 0.5 * soaked);
    const float white  = max(mix(0.55, 0.85, thick) * frost * mix(0.75, 1.0, grain.x), 0.8 * iceCracks(p, Ng, frozen));
    const vec2  swells = ICE_SWELLS * (groundRelief(0.7 * p.xz, 64).yz + groundRelief(2.9 * p.xz, 65).yz);
    vec3  color = mix(ICE_CLEAR, ICE_WHITE, white);
    float rough = mix(ICE_CLEAR_ROUGH, ICE_WHITE_ROUGH, white * (1.0 - 0.8 * soaked));
    vec3  iced  = normalize(Ng + vec3(swells.x, 0.0, swells.y));

    const float lies = ICE_SWEPT * u_weather.snow.x * open;
    if (lies > 0.0) {
        const vec3  heaps = snowHeaps(p, Ng);
        const float last  = clamp(0.5 + 1.1 * (clouds - 0.5) + 0.5 * (heaps.x - 0.5), 0.0, 1.0);
        const Snow  snow  = snowOf(smoothstep(last - 0.10, last + 0.08, lies), heaps, Ng);
        color = mix(color, SNOW_COLOR, snow.covers);
        rough = mix(rough, SNOW_ROUGHNESS, snow.covers);
        iced  = normalize(mix(iced, snow.N, snow.covers));
    }
    s.albedo    = mix(s.albedo, color, covers);
    s.roughness = mix(s.roughness, rough, covers);
    s.metallic *= 1.0 - covers;
    s.opacity   = mix(s.opacity, 1.0, 0.9 * covers);
    N           = normalize(mix(N, iced, covers));
}

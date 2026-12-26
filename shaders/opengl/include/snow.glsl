/** The snow that lies on a surface: in joints, in hollows and in patches first, then over all that faces up. A part of weathered.glsl. */

const vec3  SNOW_COLOR     = vec3(0.86, 0.89, 0.93);
const float SNOW_ROUGHNESS = 0.80;
const float SNOW_ON_LEAVES = 0.65;  ///< How far it covers a leaf or a blade at the most.
const float SNOW_HOLLOWS   = 0.50;  ///< How much less light the deepest hollow between its heaps gets.

/// Three sizes of its heaps, from drifts to grain: how many lie on a meter, and how high they are, in meters.
const vec3 SNOW_HEAPS  = vec3(0.45, 2.1, 17.0);
const vec3 SNOW_HEIGHT = vec3(0.32, 0.085, 0.005);

const float SNOW_DRIFTS = 0.55;  ///< How far it is blown in under what keeps it off, and how high that must stand to do so, in meters.
const float SNOW_RAGGED = 0.40;  ///< How far its edge there strays, in meters.

struct Snow {
    float covers;  ///< 0 for none to 1.
    vec3  N;       ///< Of its own surface.
    float ao;      ///< How open its hollows lie to the sky.
};

const Snow NO_SNOW = Snow(0.0, vec3(0.0, 1.0, 0.0), 1.0);

/// The snow on the surface @p s of normal @p N at @p p, on geometry that faces @p Ng.
Snow snowOn(Surface s, vec3 N, vec3 p, vec3 Ng) {
    float lies = 1.25 * u_weather.snow.x * smoothstep(0.35, 0.80, mix(Ng.y, N.y, 0.5));
    if (lies <= 0.0) return NO_SNOW;
    const vec2 strays = SNOW_RAGGED * (vec2(groundNoise(SNOW_HEAPS.y * p.xz, 9), groundNoise(SNOW_HEAPS.y * p.xz, 10)) - 0.5);
    lies *= openAround(p + vec3(strays.x, SNOW_DRIFTS, strays.y), SNOW_DRIFTS / u_shadow.sky.params.y);
    if (lies <= 0.0) return NO_SNOW;
    // Heaps finer than a pixel are taken as their mean.
    const vec3 seen = 1.0 - smoothstep(vec3(0.4), vec3(1.5), surfaceFootprint(p, Ng) * SNOW_HEAPS);
    const vec3 wide = seen.x * groundRelief(SNOW_HEAPS.x * p.xz, 6);
    const vec3 near = seen.y * groundRelief(SNOW_HEAPS.y * p.xz + wide.yz, 7);
    const vec3 fine = seen.z * groundRelief(SNOW_HEAPS.z * p.xz, 8);
    const float patches = 0.5 + 0.65 * (wide.x - 0.5 * seen.x) + 0.35 * (near.x - 0.5 * seen.y);
    const float needs   = clamp(patches + 0.5 * (standsOut(s, N, Ng) - 0.75), 0.0, 1.0);
    const vec3  steep   = SNOW_HEAPS * SNOW_HEIGHT;
    // It lies deepest where it lay first, so its own surface falls toward where it came last.
    const vec2  slope   = steep.x * wide.yz + steep.y * near.yz + steep.z * fine.yz;
    return Snow(smoothstep(needs, needs + 0.25, lies), normalize(Ng + vec3(slope.x, 0.0, slope.y)), 1.0 - SNOW_HOLLOWS * patches);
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

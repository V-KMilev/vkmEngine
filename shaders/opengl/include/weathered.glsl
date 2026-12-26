/** What the weather leaves on a surface that lies open to the sky: water and snow. It needs surface.glsl and open_sky.glsl first. */

#include "ground_noise.glsl"

/// Whether the material is a leaf or a blade of grass.
bool isLeaf() {
    return u_material.subsurface > 0.0 || u_material.type == MAT_ALPHA_MASK;
}

/// How far a place of the surface @p s stands out of the joints and hollows of its maps, 1 for the top of a stone.
float standsOut(Surface s, vec3 N, vec3 Ng) {
    return clamp(s.ao, 0.0, 1.0) - 0.8 * clamp(1.0 - dot(N, Ng), 0.0, 1.0);
}

#include "rain_rings.glsl"
#include "snow.glsl"
#include "wet.glsl"

const float SNOW_WETS = 0.25;  ///< With this much snow about, the ground between it is wet.

/// Wets the surface @p s of normal @p N at @p p, on geometry that faces @p Ng, and lays snow on it, by the share of the weather that reaches it. Puddles stand on it where it @p holds them. Returns the slopes over which a light spreads (wetSurface).
vec2 weatherSurface(inout Surface s, inout vec3 N, vec3 p, vec3 Ng, bool holds) {
#ifdef SKINNED
    // A figure shakes it off.
    const Snow  snow  = NO_SNOW;
    const float melts = 0.0;
#else
    const Snow  snow  = u_weather.snow.x > 0.0 ? snowOn(s, N, p, Ng) : NO_SNOW;
    const float melts = smoothstep(0.0, SNOW_WETS, u_weather.snow.x) * smoothstep(SNOW_LIES.x, SNOW_LIES.y, Ng.y);
#endif
    float fine = 0.0;
    if (snow.covers < 1.0) fine = wetSurface(s, N, p, Ng, max(u_weather.rain.y, smoothstep(0.0, SNOW_WETS, u_weather.snow.x)), holds);
    if (snow.covers > 0.0) coverIn(snow, s, N);
    return fine * (1.0 - snow.covers);
}

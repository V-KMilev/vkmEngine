/** The scene's waves and each water's share of them (b_waterBodies), as WaveSurface (core/frame/water/wave_surface.cpp) states them on the CPU, term for term, so that what gameplay floats rides what is drawn. WaveBlock is WaveUBO and WaterBody is WaterBodyGPU (frame/water/gl_water.h). */

#include "constants.glsl"

/// Where @p point falls across a shore's @p square, 0..1 each way. The square's xy is its corner on the XZ plane (least X, most Z), z its edge.
vec2 shoreUV(vec2 point, vec4 square) {
    return vec2(point.x - square.x, square.y - point.y) / square.z;
}

/// The inverse of shoreUV.
vec2 shorePoint(vec2 uv, vec4 square) {
    return vec2(square.x + uv.x * square.z, square.y - uv.y * square.z);
}

layout(std140, binding = UBO_WAVES) uniform WaveBlock {
    vec4 place;
    vec4 detail;
    vec4 squeeze;
    vec4 tiles;
    vec4 bands;
    vec4 spectrum;
    vec4 spread;
    vec4 rippling;
    vec4 swell;
    vec4 surges[2 * MAX_WAVE_SURGES];
} u_waves;

/// A water's share of the scene's waves and ripples, and its foam.
struct WaterBody {
    vec4 shares;
    vec4 shore;
};
layout(std430, binding = SSBO_WATER_BODIES) readonly buffer WaterBodies {
    WaterBody b_waterBodies[];
};

/// A texel of a swell cascade (SwellTexel, core/frame/water/swell.h).
struct SwellTexel {
    vec4 moved;   ///< The carry (X, up, Z), and in w its X's change along Z.
    vec4 slopes;  ///< The height's change along X (x) and Z (y), the carry's X along X (z) and its Z along Z (w).
};

// Readonly, unless the including pass, which draws the swell, defines it first.
#ifndef SWELL_ACCESS
#define SWELL_ACCESS readonly
#endif

/// Every cascade's grid, SWELL_FIELD texels square in rows of Z, then the foam each crest left there.
layout(std430, binding = SSBO_SWELL) SWELL_ACCESS buffer SwellBlock {
    SwellTexel b_swell[MAX_SWELL_CASCADES * SWELL_FIELD * SWELL_FIELD];
    float      b_swellFoam[MAX_SWELL_CASCADES * SWELL_FIELD * SWELL_FIELD];
};

/// What a crest's foam sheds a second once the crest has passed, in squeezes that it rarely passes.
const float FOAM_FADE = 0.12;

/// The water resting at a point of the plane, once the waves have moved it.
struct WavePoint {
    vec3 offset;  ///< From the rest position.
    vec3 alongX;  ///< The surface's tangents by rest X and Z, which also say how it is squeezed.
    vec3 alongZ;
};

/// The share of the waves left at a rest point as they fade out: 1 inside the calm radius, 0 from the still one out.
float wavesFade(vec2 rest) {
    float calm  = u_waves.place.z;
    float still = u_waves.place.w;
    if (still <= calm) return 1.0;
    float u = clamp((length(rest - u_waves.place.xy) - calm) / (still - calm), 0.0, 1.0);
    return 1.0 - u * u * (3.0 - 2.0 * u);
}

/// The slope of wavesFade by rest X and Z.
vec2 wavesFadeSlope(vec2 rest) {
    float calm  = u_waves.place.z;
    float still = u_waves.place.w;
    if (still <= calm) return vec2(0.0);
    vec2  off = rest - u_waves.place.xy;
    float r   = length(off);
    float u   = (r - calm) / (still - calm);
    if (r <= 0.0 || u <= 0.0 || u >= 1.0) return vec2(0.0);
    return -6.0 * u * (1.0 - u) / (still - calm) * off / r;
}

/// How much a surge's crest foams, and the height in meters at which it foams that much; a lower surge foams less in proportion.
const float SURGE_FOAM        = 1.1;
const float SURGE_FOAM_HEIGHT = 0.5;

/// Surge @p i about @p rest; false when it is unused or @p rest lies outside it. @p size is its height, half width and half length, @p dir the way it rolls, @p u and @p v where @p rest lies across it (-1..1 along the roll and along the crest), and @p end how far into a tapered end v reaches (0..1).
bool surgeAround(int i, vec2 rest, out vec3 size, out vec2 dir, out float u, out float v, out float end) {
    vec4 place = u_waves.surges[2 * i];
    size       = u_waves.surges[2 * i + 1].xyz;
    if (size.x <= 0.0 || size.y <= 0.0 || size.z <= 0.0) return false;
    vec2 off = rest - place.xy;
    dir      = place.zw;
    u        = dot(off, dir) / size.y;
    v        = dot(off, vec2(-dir.y, dir.x)) / size.z;
    end      = clamp((abs(v) - SURGE_WHOLE) / (1.0 - SURGE_WHOLE), 0.0, 1.0);
    return abs(u) < 1.0 && abs(v) < 1.0;
}

/// The share of a surge's height kept @p end into its taper, falling smoothly from whole to none.
float surgeTaper(float end) {
    return 1.0 - end * end * (3.0 - 2.0 * end);
}

/// Every surge's rise at @p rest (x) and its slopes by rest X and Z (y, z), as WaveSurface's surgeAt.
vec3 surgeAt(vec2 rest) {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < MAX_WAVE_SURGES; ++i) {
        vec3  size;
        vec2  dir;
        float u, v, e;
        if (!surgeAround(i, rest, size, dir, u, v, e)) continue;
        float bump   = 0.5 + 0.5 * cos(PI * u);
        float dBump  = -0.5 * PI * sin(PI * u) / size.y;
        float taper  = surgeTaper(e);
        float dTaper = -6.0 * e * (1.0 - e) / ((1.0 - SURGE_WHOLE) * size.z) * (v < 0.0 ? -1.0 : 1.0);
        vec2  slope  = size.x * (dBump * taper * dir + bump * dTaper * vec2(-dir.y, dir.x));
        sum += vec3(size.x * bump * taper, slope);
    }
    return sum;
}

/// The foam along the surges' crests at @p rest, in the squeezes that waterShade's pressed counts.
float surgeFoam(vec2 rest) {
    float most = 0.0;
    for (int i = 0; i < MAX_WAVE_SURGES; ++i) {
        vec3  size;
        vec2  dir;
        float u, v, e;
        if (!surgeAround(i, rest, size, dir, u, v, e)) continue;
        float bump  = 0.5 + 0.5 * cos(PI * u);
        float taper = surgeTaper(e);
        float top   = bump * bump;
        most = max(most, SURGE_FOAM * top * top * taper * min(size.x / SURGE_FOAM_HEIGHT, 1.0));
    }
    return most;
}

/// The four texels of swell cascade @p c round @p rest and their weights, as SwellMoment reads between texels.
void swellCorners(int c, vec2 rest, out int at[4], out vec4 weight) {
    const vec2  p    = rest / u_waves.swell[c] * float(SWELL_FIELD);
    const vec2  low  = floor(p);
    const vec2  f    = p - low;
    const int   x0   = ((int(low.x) % SWELL_FIELD) + SWELL_FIELD) % SWELL_FIELD;
    const int   z0   = ((int(low.y) % SWELL_FIELD) + SWELL_FIELD) % SWELL_FIELD;
    const int   x1   = (x0 + 1) % SWELL_FIELD;
    const int   z1   = (z0 + 1) % SWELL_FIELD;
    const int   base = c * SWELL_FIELD * SWELL_FIELD;
    at[0] = base + z0 * SWELL_FIELD + x0;
    at[1] = base + z0 * SWELL_FIELD + x1;
    at[2] = base + z1 * SWELL_FIELD + x0;
    at[3] = base + z1 * SWELL_FIELD + x1;
    weight = vec4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
}

/// @p share of the waves at @p rest, faded: where the water goes and the surface's tangents there. A surge only lifts it.
WavePoint wavesAt(vec2 rest, float share) {
    float fade   = wavesFade(rest);
    vec3  offset = vec3(0.0);
    vec3  alongX = vec3(0.0);
    vec3  alongZ = vec3(0.0);
    int   count  = fade > 0.0 ? int(u_waves.detail.w) : 0;
    for (int c = 0; c < count; ++c) {
        int  at[4];
        vec4 weight;
        swellCorners(c, rest, at, weight);
        for (int i = 0; i < 4; ++i) {
            const vec4 m = b_swell[at[i]].moved;
            const vec4 s = b_swell[at[i]].slopes;
            offset += m.xyz * weight[i];
            alongX += vec3(s.z, s.x, m.w) * weight[i];
            alongZ += vec3(m.w, s.y, s.w) * weight[i];
        }
    }
    vec2 slope = wavesFadeSlope(rest);
    vec3 surge = surgeAt(rest);

    const vec3 tiltX = alongX * fade + offset * slope.x + vec3(0.0, surge.y, 0.0);
    const vec3 tiltZ = alongZ * fade + offset * slope.y + vec3(0.0, surge.z, 0.0);

    WavePoint water;
    water.offset = (offset * fade + vec3(0.0, surge.x, 0.0)) * share;
    water.alongX = vec3(1.0, 0.0, 0.0) + tiltX * share;
    water.alongZ = vec3(0.0, 0.0, 1.0) + tiltZ * share;
    return water;
}

/// Moves @p worldPos, a vertex of the water @p body, by its share of the waves and returns the share. @p water is set only where the share is above 0. Both of water's stages place it by this, so that their depths agree (GLDepth::EYE_TEST_EQUAL).
float moveWater(uint body, inout vec4 worldPos, out WavePoint water) {
    const float share = b_waterBodies[body].shares.x;
    if (share > 0.0) {
        water = wavesAt(worldPos.xz, share);
        worldPos.xyz += water.offset;
    }
    return share;
}

/// The water's height above its rest over @p point on the XZ plane, moved by @p share of the waves. Its rest point is found by Newton's steps on the tangents, as WaveSurface::heightAt finds it.
float wavesHeightAt(vec2 point, float share) {
    vec2  rest     = point;
    vec2  nearest  = point;
    float nearMiss = 3.4e38;
    for (int i = 0; i < WAVE_INVERSE_STEPS; ++i) {
        WavePoint water = wavesAt(rest, share);
        vec2      miss  = rest + water.offset.xz - point;
        float     off   = length(miss);
        if (off < nearMiss) {
            nearMiss = off;
            nearest  = rest;
        }
        if (off <= WAVE_INVERSE_TOLERANCE) break;
        // The Jacobian of rest + offset by rest, on X and Z.
        float xx = water.alongX.x, xz = water.alongX.z, zx = water.alongZ.x, zz = water.alongZ.z;
        float turn = xx * zz - zx * xz;
        rest -= turn > 0.0 ? vec2(zz * miss.x - zx * miss.y, xx * miss.y - xz * miss.x) / turn : miss;
    }
    return wavesAt(nearest, share).offset.y;
}

/// The foam that crests left at @p rest, in waterShade's pressed, summed over the cascades and faded.
float lingeringFoam(vec2 rest) {
    if (u_waves.squeeze.x <= 0.0) return 0.0;
    float most  = 0.0;
    int   count = int(u_waves.detail.w);
    for (int c = 0; c < count; ++c) {
        int  at[4];
        vec4 weight;
        swellCorners(c, rest, at, weight);
        for (int i = 0; i < 4; ++i) most += b_swellFoam[at[i]] * weight[i];
    }
    return wavesFade(rest) * most;
}

/// The maps' coordinates at a rest point: laid over the water, drifting with the wind.
vec2 wavesUV(vec2 rest) {
    return rest * u_waves.detail.z - u_waves.detail.xy;
}

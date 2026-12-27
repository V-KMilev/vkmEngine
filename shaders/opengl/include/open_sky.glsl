/** What lies open to the sky: the heights of what casts a shadow, as they are seen from straight above around the eye (GLShadowAtlas, OPEN_SKY_LAYER). It needs shadows.glsl first. */

#include "camera.glsl"
#include "weather.glsl"

layout(binding = WEATHER_SLOT_OPEN_SKY) uniform sampler2D u_openSky;  ///< Read while u_shadow.openSky, wrapping.

/// How far under what covers it a point still counts as open, and from where on as covered, in meters: a layer draws what stands far off with less detail, so it lies a little off.
const float COVER_BEGINS = 0.15;
const float COVER_WHOLE  = 0.45;

/// How far before a wall it is read how open it lies, in meters: over the wall itself the map holds its top.
const float WALL_OFFSET = 0.3;

/// The share of the map's reach around the eye over which it fades into open sky.
const float OPEN_SKY_FADE = 0.1;

vec3 onOpenSky(vec3 p) {
    return (u_shadow.sky.lightVP * vec4(p, 1.0)).xyz * 0.5 + 0.5;
}

/// The same with its xy in texels.
vec3 inTexels(vec3 p) {
    return onOpenSky(p) * vec3(vec2(OPEN_SKY_RES), 1.0);
}

/// How far the map is to be believed at @p p: 0 past its edge.
float openSkyKnows(vec3 p) {
    if (u_shadow.openSky == 0) return 0.0;
    const vec2  away  = abs(p.xz - u_camera.cameraPosition.xz);
    const float reach = 0.98 * 0.5 * u_shadow.sky.params.y * float(OPEN_SKY_RES);
    return 1.0 - smoothstep(reach * (1.0 - OPEN_SKY_FADE), reach, max(away.x, away.y));
}

const float NO_HEIGHT = -1e6;  ///< Where nothing stands: far under the world.

/// The height that the map's depth @p depth stands for.
float heightOf(float depth) {
    if (depth >= 1.0) return NO_HEIGHT;
    return (depth * 2.0 - 1.0 - u_shadow.sky.lightVP[3][2]) / u_shadow.sky.lightVP[1][2];
}

/// The height of what stands highest over @p p's place on the ground.
float topAt(vec3 p) {
    const vec2 uv = (floor(onOpenSky(p).xy * float(OPEN_SKY_RES)) + 0.5) / float(OPEN_SKY_RES);
    return heightOf(textureLod(u_openSky, uv, 0.0).r);
}

/// The share of the four texels round @p at that do not cover it, the nearer the more. @p at is in the map, its xy in texels; one counts as covered from @p begins meters under a texel's height on, and wholly from @p whole.
float openAt(vec3 at, float begins, float whole) {
    const vec2 grid  = at.xy - 0.5;
    const vec2 f     = fract(grid);
    const vec4 under = (at.z - textureGather(u_openSky, (floor(grid) + 1.0) / float(OPEN_SKY_RES))) * u_shadow.sky.params.z;
    const vec4 lit   = 1.0 - smoothstep(vec4(begins), vec4(whole), under);
    return mix(mix(lit.w, lit.z, f.x), mix(lit.x, lit.y, f.x), f.y);
}

/// Four places round a point, each at another distance along either axis, so a straight edge lets them out one by one.
const vec2 AROUND[4] = vec2[](vec2(-1.0, -0.33), vec2(-0.33, 1.0), vec2(0.33, -1.0), vec2(1.0, 0.33));

/// How much of the rain reaches @p p, 1 in the open to 0 under a roof, over a soft edge.
float openToSky(vec3 p) {
    const float knows = openSkyKnows(p);
    if (knows <= 0.0) return 1.0;
    const vec3 at = inTexels(p);
    float open = 0.0;
    for (int i = 0; i < 4; ++i) open += 0.25 * openAt(at + vec3(AROUND[i], 0.0), COVER_BEGINS, COVER_WHOLE);
    return mix(1.0, open, knows);
}

/// How open the surface at @p p lies, on geometry that faces @p Ng.
float surfaceOpenToSky(vec3 p, vec3 Ng) {
    return openToSky(p + vec3(Ng.x, 0.0, Ng.z) * WALL_OFFSET);
}

/// How far under what covers it a point in the air lies indoors, in meters: what the map is off by.
const float ROOF_BEGINS = 0.05;

/// The places along a stretch of a way that are asked whether they lie open.
const int OPEN_READS = 4;

/// The share of the way from @p from to @p to that lies open. A place right under a roof counts as covered, or the air over it would show through.
float openBetween(vec3 from, vec3 to) {
    float open = 0.0;
    for (int i = 0; i < OPEN_READS; ++i) {
        const vec3  p     = mix(from, to, (float(i) + 0.5) / float(OPEN_READS));
        const float knows = openSkyKnows(p);
        open += knows <= 0.0 ? 1.0 : mix(1.0, openAt(inTexels(p), 0.0, ROOF_BEGINS), knows);
    }
    return open / float(OPEN_READS);
}

/// Whether something stands over a place in the air, @p at as inTexels gives it.
bool roofed(vec3 at) {
    const float top = textureLod(u_openSky, (floor(at.xy) + 0.5) / float(OPEN_SKY_RES), 0.0).r;
    return (at.z - top) * u_shadow.sky.params.z > ROOF_BEGINS;
}

/// How far off a surface it is asked whether that lies under a cover, in meters: past the texel that holds its own height.
const float OFF_SURFACE = 0.15;

/// How far in under a cover the air from outside reaches, in meters: what lies under the eaves of its own roof stands in it.
const float REACHES_IN = 1.0;

/// The least share of the light that is seen to be missing: half a step of a display's color.
const float SEEN = 0.5 / 255.0;

/// How much of the way from the surface at @p p, which faces @p Ng, to the viewer along @p V lies under a cover before the air from outside is met, in meters: 0 for a surface in that air, and the whole way where it is never met. It is 0 too while no roof keeps any of the air out.
float coveredWay(vec3 p, vec3 Ng, vec3 V) {
    const float whole = cameraIsPerspective() ? distance(u_camera.cameraPosition.xyz, p) : viewDepthOf(p);
    if (u_weather.air.w * whole < SEEN || openSkyKnows(p) <= 0.0) return 0.0;
    const vec3 at    = inTexels(p);
    const vec3 meter = inTexels(p + V) - at;
    float under = 0.0;
    float open  = min(REACHES_IN, whole);
    if (!roofed(at + open * meter) || !roofed(inTexels(p + OFF_SURFACE * Ng))) return 0.0;
    // Each look is twice as far on as the last, and then the edge is halved in on, to half a texel of the map or to where the air between takes too little to see.
    do {
        if (open >= whole) return whole;
        under = open;
        open  = min(2.0 * open + REACHES_IN, whole);
    } while (roofed(at + open * meter));
    const float fine = max(0.5 * u_shadow.sky.params.y, SEEN / u_weather.air.w);
    while (open - under > fine) {
        const float middle = 0.5 * (under + open);
        if (roofed(at + middle * meter)) under = middle;
        else                             open  = middle;
    }
    return open - REACHES_IN;
}

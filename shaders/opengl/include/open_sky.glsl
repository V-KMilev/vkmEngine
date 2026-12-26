/** What lies open to the sky: the heights of what casts a shadow, as they are seen from straight above around the eye (GLShadowAtlas, OPEN_SKY_LAYER). It needs shadows.glsl first. */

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

/// How far the map is to be believed at @p p: 0 past its edge.
float openSkyKnows(vec3 p) {
    if (u_shadow.openSky == 0) return 0.0;
    const vec2  away  = abs(p.xz - u_camera.cameraPosition.xz);
    const float reach = 0.98 * 0.5 * u_shadow.sky.params.y * float(textureSize(u_openSky, 0).x);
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
    const vec2  size  = vec2(textureSize(u_openSky, 0));
    const vec2  uv    = (floor(onOpenSky(p).xy * size) + 0.5) / size;
    return heightOf(textureLod(u_openSky, uv, 0.0).r);
}

/// Four places round a point, each at another distance along either axis, so a straight edge lets them out one by one.
const vec2 AROUND[4] = vec2[](vec2(-1.0, -0.33), vec2(-0.33, 1.0), vec2(0.33, -1.0), vec2(1.0, 0.33));

/// The share of the ground round @p p, up to @p apart texels of the map to each side, that lies open.
float openAround(vec3 p, float apart) {
    const float knows = openSkyKnows(p);
    if (knows <= 0.0) return 1.0;
    const vec2  size = vec2(textureSize(u_openSky, 0));
    const vec3  at   = onOpenSky(p);
    const float span = u_shadow.sky.params.z;
    float open = 0.0;
    for (int i = 0; i < 4; ++i) {
        const vec2 grid  = at.xy * size + apart * AROUND[i] - 0.5;
        const vec2 f     = fract(grid);
        const vec4 under = (at.z - textureGather(u_openSky, (floor(grid) + 1.0) / size)) * span;
        const vec4 lit   = 1.0 - smoothstep(vec4(COVER_BEGINS), vec4(COVER_WHOLE), under);
        open += 0.25 * mix(mix(lit.w, lit.z, f.x), mix(lit.x, lit.y, f.x), f.y);
    }
    return mix(1.0, open, knows);
}

/// How much of the rain reaches @p p, 1 in the open to 0 under a roof, over a soft edge.
float openToSky(vec3 p) {
    return openAround(p, 1.0);
}

/// How open the surface at @p p lies, on geometry that faces @p Ng.
float surfaceOpenToSky(vec3 p, vec3 Ng) {
    return openToSky(p + vec3(Ng.x, 0.0, Ng.z) * WALL_OFFSET);
}

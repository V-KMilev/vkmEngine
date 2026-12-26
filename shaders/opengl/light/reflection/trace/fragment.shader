/** Reflection trace: where each glossy pixel's ray meets the scene or ends in the sky, marched in screen space against this frame's depth and bisected to the texel. The ray reflects the interpolated G-buffer normal, as one ray per pixel would turn a normal map into a speckle of hits and misses. */

out vec4 Hit;  ///< xy the hit's uv, z its trust (0 for none), w its chain level over the last.

layout(binding = POST_SLOT_SCENE_COLOR)   uniform sampler2D u_sceneColor;
layout(binding = POST_SLOT_SCENE_DEPTH)   uniform sampler2D u_sceneDepth;
layout(binding = REFLECT_SLOT_WEIGHT)     uniform sampler2D u_weight;

uniform float u_maxLod;        ///< The color chain's last level.
uniform int   u_traceStep;     ///< Pixels a hit stands for on each axis: 1, or 2 at half resolution and for wet ground.

#include "../scene_read.glsl"
#include "../found.glsl"

/// A mirror takes the most steps, a lobe BLURRED_ROUGHNESS wide or wider the fewest, as its blur hides a thin object that a coarse march skips.
const int   MAX_STEPS         = 32;
const int   MIN_STEPS         = 12;
const int   REFINE            = 5;
const float BLURRED_ROUGHNESS = 0.6;

const float SKY_FAR = 1e4;  ///< How far off a ray that ends in the sky is taken to meet it, in meters.

const float BLUR_REACHES = 2.0;  ///< How far the color of a level of the chain holds what is beside it, in its texels.

/// How much the scene's depth changes across one texel at @p texel along the surface: the smaller one-sided difference on each axis, so that an edge is not taken for a slope. @p last is the picture's last texel.
float depthSpanAt(ivec2 texel, ivec2 last) {
    const float here  = sceneDepthAt(texel);
    const float left  = abs(here - sceneDepthAt(max(texel - ivec2(1, 0), ivec2(0))));
    const float right = abs(sceneDepthAt(min(texel + ivec2(1, 0), last)) - here);
    const float down  = abs(here - sceneDepthAt(max(texel - ivec2(0, 1), ivec2(0))));
    const float up    = abs(sceneDepthAt(min(texel + ivec2(0, 1), last)) - here);
    return max(min(left, right), min(down, up));
}

/// View depth at screen fraction @p t, interpolated through 1/w so that perspective is exact.
float rayDepth(float z0, float z1, float k0, float k1, float t) {
    return mix(z0, z1, t) / mix(k0, k1, t);
}

void main() {
    Hit = vec4(0.0);

    // The pixel at the corner of the block this hit stands for.
    const ivec2 texel     = ivec2(gl_FragCoord.xy) * u_traceStep;
    const vec4  weight    = texelFetch(u_weight, texel, 0);
    const float roughness = weight.a;
    if (!tracesReflection(weight)) return;

    const float depth = texelFetch(u_sceneDepth, texel, 0).r;
    if (isFarDepth(depth) || !sceneHasNormal(texel)) return;
    // A viewmodel's squashed depth is not where it is, so it keeps the reflection the forward pass gave it.
    if (inViewmodelBand(depth)) return;

    const vec3 n = sceneNormalAt(texel);
    if (u_film == FILM_ALONE ? !liesLevel(n) : onFilm(n, roughness)) return;

    const vec2 size  = vec2(textureSize(u_sceneDepth, 0));
    const vec3 at    = sceneViewPosAt(texel, size);
    const vec3 toEye = viewToViewer(at);
    const vec3 dir   = reflect(-toEye, n);

    // Lifted off its own surface by what the depth can resolve there.
    vec3 p0 = at + n * depthTolerance(at);

    // Cut short of the near plane: a point behind the eye projects onto the wrong side of the screen.
    const float near = u_camera.zNear;
    if (p0.z > -near) return;
    float len = SSR_MAX_DISTANCE;
    if (dir.z > 0.0) len = min(len, (-near - p0.z) / dir.z * 0.99);
    const vec3 p1 = p0 + dir * len;

    const vec4  h0 = u_camera.projection * vec4(p0, 1.0);
    const vec4  h1 = u_camera.projection * vec4(p1, 1.0);
    const float k0 = 1.0 / h0.w;
    const float k1 = 1.0 / h1.w;
    const vec2  s0 = h0.xy * k0 * 0.5 + 0.5;
    const vec2  s1 = h1.xy * k1 * 0.5 + 0.5;
    const float z0 = -p0.z * k0;
    const float z1 = -p1.z * k1;

    // How much of the sky the environment's light held back from the surface: in the open nothing, and its own reflection of the sky stays, with the detail of its normal map.
    const float heldBack = 1.0 - texelFetch(u_sceneColor, texel, 0).a;
    const bool  seeksSky = heldBack > 0.0 && dir.z < 0.0;

    // Stop where the ray leaves the picture, or else in the sky if it seeks that.
    const vec2 delta = s1 - s0;
    float tSky = seeksSky ? (SKY_FAR * k0 - z0) / (SKY_FAR * (k0 - k1) + z1 - z0) : 1.0;
    if (delta.x > 0.0) tSky = min(tSky, (1.0 - s0.x) / delta.x);
    if (delta.x < 0.0) tSky = min(tSky, -s0.x / delta.x);
    if (delta.y > 0.0) tSky = min(tSky, (1.0 - s0.y) / delta.y);
    if (delta.y < 0.0) tSky = min(tSky, -s0.y / delta.y);
    const float tEnd = min(tSky, 1.0);

    const ivec2 last   = ivec2(size) - 1;
    const float texels = length(delta * tEnd * size);
    const float budget = mix(float(MAX_STEPS), float(MIN_STEPS), min(roughness / BLURRED_ROUGHNESS, 1.0));
    const int   steps  = int(clamp(texels, 1.0, budget));
    const float stepT  = tEnd / float(steps);

    float tSeen  = 0.0;    // Where it was last in front of what the frame shows.
    float met    = -1.0;   // Where it meets the scene.
    bool  behind = false;  // Past a crossing that was refused, not yet out in front.
    for (int i = 1; i <= MAX_STEPS + 1; ++i) {
        if (i > steps + 1) break;
        // One more step leads on to the sky, too far to meet anything.
        const bool  beyond = i > steps;
        const float t      = beyond ? tSky : stepT * float(i);

        // In front of what the frame shows: keep going.
        if (rayDepth(z0, z1, k0, k1, t) <= sceneDepthAt(min(ivec2((s0 + delta * t) * size), last))) {
            tSeen  = t;
            behind = false;
            continue;
        }
        // Behind an object, only a crossing from in front is bisected, or every step behind it would bisect again.
        if (behind) continue;
        behind = true;

        // Crossed since the last step: bisect to a texel. At a real surface the gap closes; behind an edge it stays open.
        float hi = t;
        for (int r = 0; r < REFINE; ++r) {
            const float mid      = 0.5 * (tSeen + hi);
            const ivec2 midTexel = min(ivec2((s0 + delta * mid) * size), last);
            if (rayDepth(z0, z1, k0, k1, mid) > sceneDepthAt(midTexel)) hi    = mid;
            else                                                        tSeen = mid;
        }

        const ivec2 hitTexel = min(ivec2((s0 + delta * hi) * size), last);
        const float hitZ     = rayDepth(z0, z1, k0, k1, hi);
        const float gap      = hitZ - sceneDepthAt(hitTexel);
        const float step     = hitZ - rayDepth(z0, z1, k0, k1, tSeen);
        // The texel's own depth span too, which outgrows the bisected step on a surface seen edge-on.
        if (beyond || gap > 2.0 * abs(step) + depthSpanAt(hitTexel, last) + hitZ * 0.004) continue;

        // A surface facing away is a back the frame does not show. One with no normal is taken as it is.
        if (sceneHasNormal(hitTexel) && dot(sceneNormalAt(hitTexel), dir) > 0.0) continue;

        met = hi;
        break;
    }

    // It ends in the sky if that is the last that it was in front of.
    const bool inSky = met < 0.0 && seeksSky && showsSky(s0 + delta * tSeen);
    if (met < 0.0 && !inSky) return;

    const vec3  hitP     = inSky ? SKY_FAR * dir : mix(p0 * k0, p1 * k1, met) / mix(k0, k1, met);
    const float traveled = length(hitP - p0);

    // The lobe widens with the GGX alpha and the distance traveled, in texels.
    const float perTexel = u_camera.projection[1][1] * 0.5 * size.y
        / (cameraIsPerspective() ? -hitP.z : 1.0);
    const float cone     = 2.0 * traveled * roughness * roughness * perTexel;
    const float lod      = clamp(log2(max(cone, 1.0)), 0.0, u_maxLod);

    if (inSky) {
        // Read so far before the end of the sky that the blur does not hold what hides the rest, but not from the ray's first half, which can lie on the mirror itself.
        const float blur = min(BLUR_REACHES * max(cone, 1.0) * tEnd / max(texels, 1.0), 0.5 * tSeen);
        met = showsSky(s0 + delta * (tSeen + blur)) ? tSeen : tSeen - blur;
    }
    const vec2 hitUV = s0 + delta * met;

    // Faded at the screen edge and the ray's end, so that neither draws a line.
    const vec2 edge = min(hitUV, 1.0 - hitUV);
    float trust = smoothstep(0.0, 0.06, min(edge.x, edge.y));
    trust *= inSky ? heldBack : 1.0 - smoothstep(0.8, 1.0, traveled / SSR_MAX_DISTANCE);
    Hit = vec4(hitUV, trust, lod / max(u_maxLod, 1.0));
    // Read first, so that once marked the texel is not written by every hit after.
    if (imageLoad(u_found, ivec2(0)).r == 0u) imageStore(u_found, ivec2(0), uvec4(1u));
}

/** Reflection resolve: the traced color in place of the environment's that the forward pass added, as (weight x traced - added) x trust. A glossy pixel also reads its neighbors' rays, each as far as it lies on the same surface. */

out vec4 FragColor;

layout(binding = POST_SLOT_SCENE_COLOR)   uniform sampler2D u_sceneColor;
layout(binding = POST_SLOT_SCENE_DEPTH)   uniform sampler2D u_sceneDepth;
layout(binding = REFLECT_SLOT_WEIGHT)     uniform sampler2D u_weight;
layout(binding = REFLECT_SLOT_ENV)        uniform sampler2D u_env;
layout(binding = REFLECT_SLOT_TRACE)      uniform sampler2D u_hits;
layout(binding = REFLECT_SLOT_FILM)       uniform sampler2D u_streaks;  ///< What wet ground shows, for two by two pixels; read where onFilm().
layout(binding = REFLECT_SLOT_CHAIN)      uniform sampler2D u_chain;

uniform float u_maxLod;  ///< The color chain's last level; the trace stored hit levels over it.
uniform int   u_traceStep;  ///< Pixels a hit stands for on each axis: 1, or 2 at half resolution.

#include "../scene_read.glsl"
#include "../chain_read.glsl"

/// How far a surface at view position @p there lies on the plane of the one at @p p of normal @p n: 1 on it, 0 off it.
float onPlane(vec3 there, vec3 p, vec3 n) {
    return 1.0 - smoothstep(0.005, 0.02, abs(dot(n, there - p)) / -p.z);
}

/// What the wet ground of pixel @p texel shows, at view position @p p and of normal @p n: rgb the light, times a, its trust. Blended between the four nearest streaks, or their blocks show.
vec4 filmAt(ivec2 texel, vec2 size, vec3 p, vec3 n) {
    const ivec2 last  = textureSize(u_streaks, 0) - 1;
    const vec2  at    = (vec2(texel) - 0.5) / 2.0;
    const ivec2 first = ivec2(floor(at));
    const vec2  f     = fract(at);
    vec4  sum   = vec4(0.0);
    float total = 0.0;
    for (int i = 0; i < 4; ++i) {
        const ivec2 to     = ivec2(i & 1, i >> 1);
        const ivec2 own    = clamp(first + to, ivec2(0), last);
        const vec4  streak = texelFetch(u_streaks, own, 0);
        if (streak.a < 0.0) continue;
        const vec2  share = mix(1.0 - f, f, vec2(to));
        const float w     = share.x * share.y * onPlane(sceneViewPosAt(own * 2, size), p, n);
        sum   += w * streak;
        total += w;
    }
    return total > 0.0 ? sum / total : vec4(0.0);
}

/// As filmAt, of any other glossy surface of @p roughness.
vec4 glossAt(ivec2 texel, vec2 size, vec3 p, vec3 n, float roughness) {
    // Traced at half resolution, a mirror gathers too, as its upsampling.
    const int   reach = roughness < MIRROR_ROUGHNESS && u_traceStep == 1 ? 0 : 1;
    const ivec2 own   = texel / u_traceStep;
    const ivec2 last  = textureSize(u_hits, 0) - 1;
    vec4  sum   = vec4(0.0);
    float total = 0.0;
    for (int dy = -reach; dy <= reach; ++dy) {
        for (int dx = -reach; dx <= reach; ++dx) {
            const ivec2 h = clamp(own + ivec2(dx, dy), ivec2(0), last);
            const ivec2 q = h * u_traceStep;  // The pixel the hit was traced from.
            float w = exp(-0.5 * float(dx * dx + dy * dy));
            if (q != texel) {
                // Off this pixel's plane, or turned from it: another surface.
                if (!sceneHasNormal(q)) continue;
                const vec3 there = sceneNormalAt(q);
                // This pixel's trace passed that one by.
                if (u_film != FILM_NONE && onFilm(there, texelFetch(u_weight, q, 0).a)) continue;
                w *= onPlane(sceneViewPosAt(q, size), p, n) * pow(max(dot(there, n), 0.0), 8.0);
            }
            total += w;

            const vec4 hit = texelFetch(u_hits, h, 0);
            if (hit.z <= 0.0) continue;
            // Of the sky, 1 - trust was added already and as much of that stays, so the picture's sky fills it up to a whole one.
            const float share = showsSky(hit.xy) ? hit.z * (2.0 - hit.z) : hit.z;
            sum += vec4(chainAt(hit.xy, hit.w * max(u_maxLod, 1.0)) * share, hit.z) * w;
        }
    }
    return total > 0.0 ? sum / total : vec4(0.0);
}

void main() {
    const ivec2 texel = ivec2(gl_FragCoord.xy);
    const vec4  scene = texelFetch(u_sceneColor, texel, 0);
    FragColor = scene;

    const vec4 weight = texelFetch(u_weight, texel, 0);
    if (!tracesReflection(weight)) return;
    if (!sceneHasNormal(texel)) return;

    const vec2 size   = vec2(textureSize(u_sceneDepth, 0));
    const vec3 p      = sceneViewPosAt(texel, size);
    const vec3 n      = sceneNormalAt(texel);
    const vec4 traced = onFilm(n, weight.a) ? filmAt(texel, size, p, n) : glossAt(texel, size, p, n, weight.a);
    if (traced.a <= 0.0) return;

    const vec3 added = texelFetch(u_env, texel, 0).rgb;
    FragColor.rgb = max(scene.rgb + weight.rgb * traced.rgb - added * traced.a, vec3(0.0));
}

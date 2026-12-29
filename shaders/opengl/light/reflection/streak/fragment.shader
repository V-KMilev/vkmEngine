/** What wet ground shows, for two by two pixels. Seen at a slant, a lobe is long along the ray's way over the picture and narrow across it. So a lamp far off lies in the wet as a streak and not as a spot, and a house without an outline. */

out vec4 Streak;  ///< rgb the light, times a: the share of the lobe that met something. Below 0 where there is no wet ground.

layout(binding = POST_SLOT_SCENE_COLOR)   uniform sampler2D u_sceneColor;
layout(binding = POST_SLOT_SCENE_DEPTH)   uniform sampler2D u_sceneDepth;
layout(binding = REFLECT_SLOT_FILM)       uniform sampler2D u_hits;
layout(binding = REFLECT_SLOT_CHAIN)      uniform sampler2D u_chain;
layout(binding = REFLECT_SLOT_WEIGHT)     uniform sampler2D u_weight;
layout(binding = IBL_SLOT_PREFILTER)      uniform samplerCube u_prefilter;

uniform float u_maxLod;    ///< The color chain's last level; the trace stored hit levels over it.
uniform float u_skyLight;  ///< The sky's strength, 0 until one is baked.

#include "../scene_read.glsl"
#include "../chain_read.glsl"
#include "brdf.glsl"
#include "flash.glsl"
#include "noise.glsl"

const int   READS = 8;
const float REACH = 1.6;  ///< How far the lobe is read to each side of its middle, in its own lengths.

/// The sky that wet ground of view-space normal @p n shows an eye @p toEye. It is the environment's, as the forward pass has it, but not dimmed by the houses that the ray went past.
vec3 skyOver(vec3 n, vec3 toEye, float roughness) {
    const vec3 way = mat3(u_camera.invView) * lobePeak(n, reflect(-toEye, n), roughness * roughness);
    return u_skyLight * textureLod(u_prefilter, way, roughness * MAX_REFLECTION_LOD).rgb + flashAlong(way, roughness);
}

void main() {
    Streak = vec4(0.0, 0.0, 0.0, -1.0);
    const ivec2 own = ivec2(gl_FragCoord.xy);
    const vec4  hit = texelFetch(u_hits, own, 0);
    if (hit == vec4(0.0)) return;

    const ivec2 texel  = own * 2;  // The pixel the hit was traced from.
    const vec2  size   = vec2(textureSize(u_sceneDepth, 0));
    const vec2  uv     = (vec2(texel) + 0.5) / size;
    const vec3  n      = sceneNormalAt(texel);
    const vec3  toEye  = viewToViewer(sceneViewPosAt(texel, size));
    const float narrow = max(dot(n, toEye), 0.0);

    // Each read is as wide as the lobe is across, or as wide as the reads lie apart.
    const float lod     = hit.w * max(u_maxLod, 1.0);
    const float apart   = 2.0 * REACH / float(READS);
    const float readLod = max(lod + log2(max(narrow, 0.7 * apart)), 0.0);
    const vec2  way     = normalize((hit.xy - uv) * size + vec2(0.0, 1e-6)) * exp2(lod) / 2.0;

    // The rays of the pixels before and behind this one on the way go where its lobe does.
    const ivec2 last   = textureSize(u_hits, 0) - 1;
    const float begins = interleavedGradientNoise(vec2(own));  // Elsewhere for each pixel, or the reads would show as bands.
    vec4  sum   = vec4(0.0);
    float total = 0.0;
    float sky   = 0.0;  // How much of the lobe ends in the sky.
    for (int i = 0; i < READS; ++i) {
        const float place = (float(i) + begins) * apart - REACH;
        const vec4  there = texelFetch(u_hits, clamp(ivec2(round(vec2(own) + place * way)), ivec2(0), last), 0);
        if (there == vec4(0.0)) continue;
        const float w = exp(-place * place);
        total += w;
        if (there.z <= 0.0) continue;
        if (showsSky(there.xy)) sky += w * there.z;
        else                    sum += vec4(chainAt(there.xy, readLod), 1.0) * (w * there.z);
    }
    if (sky > 0.0) sum += vec4(skyOver(n, toEye, texelFetch(u_weight, texel, 0).a), 1.0) * sky;
    Streak = sum / max(total, 1e-4);
}

/** GTAO depth prefilter: linear view depth as a mip chain (depth_chain.glsl), one dispatch a level, so that far horizon steps read coarse levels. A later level folds 2x2 of the one before, weighted toward the farthest, so that a coarse level does not pull a distant surface onto a near edge (XeGTAO's depth MIP filter). */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = POST_SLOT_AO_DEPTH) uniform sampler2D u_src;
layout(binding = 0, r32f) uniform writeonly image2D u_dst;
uniform int   u_level;     ///< 0: u_src is the scene depth; else it is the level before, bound alone.

#include "camera.glsl"
#include "../depth_chain.glsl"

float fetch(ivec2 texel) {
    return texelFetch(u_src, clamp(texel, ivec2(0), textureSize(u_src, 0) - 1), 0).r;
}

void main() {
    const ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(texel, imageSize(u_dst)))) return;

    if (u_level == 0) {
        const float depth = texelFetch(u_src, texel, 0).r;
        const float stored = inViewmodelBand(depth)
            ? -VIEWMODEL_SCALE * viewmodelViewDepth(depth)
            : linearSceneDepth(depth, u_camera.invProjection);
        imageStore(u_dst, texel, vec4(stored));
        return;
    }

    const ivec2 base = texel * 2;
    const float s0 = fetch(base);
    const float s1 = fetch(base + ivec2(1, 0));
    const float s2 = fetch(base + ivec2(0, 1));
    const float s3 = fetch(base + ivec2(1, 1));
    // A texel that both layers share is sky to both.
    const bool  onViewmodel = isViewmodelDepth(max(max(s0, s1), max(s2, s3)));
    const float d0 = depthOnLayer(s0, onViewmodel);
    const float d1 = depthOnLayer(s1, onViewmodel);
    const float d2 = depthOnLayer(s2, onViewmodel);
    const float d3 = depthOnLayer(s3, onViewmodel);
    const float farthest = max(max(d0, d1), max(d2, d3));

    // Full weight within KEEP radii of the farthest texel, none past DROP.
    const float KEEP = 0.42;
    const float DROP = 1.09;
    const float scale = 1.0 / ((DROP - KEEP) * GTAO_RADIUS);
    const float w0 = clamp(1.0 - (farthest - d0 - KEEP * GTAO_RADIUS) * scale, 0.0, 1.0);
    const float w1 = clamp(1.0 - (farthest - d1 - KEEP * GTAO_RADIUS) * scale, 0.0, 1.0);
    const float w2 = clamp(1.0 - (farthest - d2 - KEEP * GTAO_RADIUS) * scale, 0.0, 1.0);
    const float w3 = clamp(1.0 - (farthest - d3 - KEEP * GTAO_RADIUS) * scale, 0.0, 1.0);
    const float folded = (w0 * d0 + w1 * d1 + w2 * d2 + w3 * d3) / (w0 + w1 + w2 + w3);
    imageStore(u_dst, texel, vec4(onViewmodel ? -folded : folded));
}

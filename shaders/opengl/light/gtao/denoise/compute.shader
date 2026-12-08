/** GTAO denoise: visibility and bent normal averaged over a 5x5 neighborhood on the pixel's own surface, then shaped into the AO factor. A neighbor counts by a Gaussian of its distance and by how nearly its depth lies on the pixel's plane (XeGTAO's edge-aware weighting), so that occlusion does not bleed across a silhouette. Runs at half size, as the search does. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

/// r the encoded visibility, gb the octahedral bent normal.
layout(binding = POST_SLOT_AO)       uniform sampler2D u_raw;
/// Linear view depth (depth_chain.glsl). Level 0 is the scene's size.
layout(binding = POST_SLOT_AO_DEPTH) uniform sampler2D u_depthMips;
layout(binding = 0, rgba8) uniform writeonly image2D u_dst;

#include "normal_codec.glsl"
#include "../depth_chain.glsl"
#include "../visibility.glsl"

const int   RADIUS    = 2;
const float SIGMA     = 1.5;   ///< In pixels.

/// The group's pixels and a RADIUS border, fetched and decoded once.
const int TILE = GROUP_IMAGE + 2 * RADIUS;
shared float s_depth[TILE * TILE];
shared vec4  s_aoBent[TILE * TILE];  ///< The visibility, then the decoded bent normal.

float gaussian(int distanceSq) {
    return exp(-0.5 * float(distanceSq) / (SIGMA * SIGMA));
}

float tileDepth(ivec2 local, bool onViewmodel) {
    return depthOnLayer(s_depth[local.y * TILE + local.x], onViewmodel);
}

/// GTAO_INTENSITY scales the occluded part, GTAO_POWER sharpens it.
float shapedAO(float visibility) {
    return pow(clamp(1.0 - GTAO_INTENSITY * (1.0 - visibility), 0.0, 1.0), GTAO_POWER);
}

void main() {
    const ivec2 size  = imageSize(u_dst);
    const ivec2 last  = size - 1;
    const ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 base  = ivec2(gl_WorkGroupID.xy) * GROUP_IMAGE - RADIUS;

    // Every thread loads before any may leave: all must reach the barrier.
    const int thread = int(gl_LocalInvocationIndex);
    for (int i = thread; i < TILE * TILE; i += GROUP_IMAGE * GROUP_IMAGE) {
        const ivec2 q = clamp(base + ivec2(i % TILE, i / TILE), ivec2(0), last);
        const vec4 raw = texelFetch(u_raw, q, 0);
        s_depth[i]  = texelFetch(u_depthMips, q * 2, 0).r;
        s_aoBent[i] = vec4(decodeVisibility(raw.r), octDecode(raw.gb));
    }
    barrier();

    if (any(greaterThanEqual(texel, size))) return;
    const ivec2 local       = ivec2(gl_LocalInvocationID.xy) + RADIUS;
    const vec4  center      = s_aoBent[local.y * TILE + local.x];
    const bool  onViewmodel = isViewmodelDepth(s_depth[local.y * TILE + local.x]);
    const float z           = tileDepth(local, onViewmodel);
    if (z >= SKY_DEPTH) {
        imageStore(u_dst, texel, vec4(shapedAO(center.x), octEncode(center.yzw), 1.0));
        return;
    }

    // The slope from whichever neighbor on each axis is nearer the pixel's depth.
    const float zl   = tileDepth(local - ivec2(1, 0), onViewmodel);
    const float zr   = tileDepth(local + ivec2(1, 0), onViewmodel);
    const float zd   = tileDepth(local - ivec2(0, 1), onViewmodel);
    const float zu   = tileDepth(local + ivec2(0, 1), onViewmodel);
    const float dzdx = abs(zr - z) < abs(z - zl) ? zr - z : z - zl;
    const float dzdy = abs(zu - z) < abs(z - zd) ? zu - z : z - zd;
    const float band = depthBand(z);

    float ao    = 0.0;
    vec3  bent  = vec3(0.0);
    float total = 0.0;
    for (int dy = -RADIUS; dy <= RADIUS; ++dy) {
        for (int dx = -RADIUS; dx <= RADIUS; ++dx) {
            const ivec2 at  = local + ivec2(dx, dy);
            const float off = abs(tileDepth(at, onViewmodel) - (z + float(dx) * dzdx + float(dy) * dzdy));
            const float w   = gaussian(dx * dx + dy * dy) * clamp(1.0 - off / band, 0.0, 1.0);
            if (w <= 0.0) continue;

            // Averaged decoded: a blend of two octahedral encodings is not the encoding of their blend.
            const vec4 neighbor = s_aoBent[at.y * TILE + at.x];
            ao    += neighbor.x * w;
            bent  += neighbor.yzw * w;
            total += w;
        }
    }

    // The center's weight is one, so total is never zero.
    const vec3 bentN = dot(bent, bent) > 1e-8 ? normalize(bent) : center.yzw;
    imageStore(u_dst, texel, vec4(shapedAO(ao / total), octEncode(bentN), 1.0));
}

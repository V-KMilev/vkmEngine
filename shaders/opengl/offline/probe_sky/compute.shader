/** The share of the sky that a reflection probe's center sees, as a texel there facing up would (GLProbeBaker): each face's sky, weighed by each direction's cosine to up and its texel's solid angle, summed into the probe's layer. A texel shows the sky where no surface wrote its depth. One group a face. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = BAKE_SLOT_SOURCE) uniform sampler2D u_depth;

/// Per layer: x the sky's weight that the faces showed, y every direction's above the horizon. The rest is room, as a uniform block has it (probes.glsl).
layout(std430, binding = SSBO_PROBE_SKY) buffer ProbeSky {
    vec4 b_probeSky[];
};

uniform mat3 u_toWorld;  ///< The face's view directions into the world's.
uniform int  u_layer;
uniform int  u_face;     ///< Face 0 starts the layer's sums over.

shared vec2 s_sum[GROUP_IMAGE * GROUP_IMAGE];

void main() {
    const ivec2 size = textureSize(u_depth, 0);
    const ivec2 lane = ivec2(gl_LocalInvocationID.xy);
    vec2 sum = vec2(0.0);
    for (int y = lane.y; y < size.y; y += GROUP_IMAGE) {
        for (int x = lane.x; x < size.x; x += GROUP_IMAGE) {
            // A 90-degree face: the view direction through a texel is its NDC at z = -1.
            const vec3  d      = vec3((vec2(x, y) + 0.5) / vec2(size) * 2.0 - 1.0, -1.0);
            const float apart2 = dot(d, d);
            // The cosine to up, |d| over, times the texel's solid angle, |d|^3 over.
            const float w   = max((u_toWorld * d).y, 0.0) / (apart2 * apart2);
            const float sky = texelFetch(u_depth, ivec2(x, y), 0).r == FAR_DEPTH ? 1.0 : 0.0;
            sum += vec2(w * sky, w);
        }
    }
    const uint i = gl_LocalInvocationIndex;
    s_sum[i] = sum;
    barrier();
    for (uint apart = uint(GROUP_IMAGE * GROUP_IMAGE / 2); apart > 0u; apart /= 2u) {
        if (i < apart) s_sum[i] += s_sum[i + apart];
        barrier();
    }
    if (i == 0u) b_probeSky[u_layer].xy = (u_face == 0 ? vec2(0.0) : b_probeSky[u_layer].xy) + s_sum[0];
}

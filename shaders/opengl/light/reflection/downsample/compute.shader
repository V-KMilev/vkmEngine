/** Reflection chain downsample: each level from the one before by the 13-tap filter. The first, from the lit scene, is Karis-weighted at the frame's exposure, so that one glint does not bleed into every level below. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = REFLECT_SLOT_CHAIN) uniform sampler2D u_src;  ///< The level before, bound alone.
layout(binding = 0, rgba16f) uniform writeonly image2D u_dst;
uniform int   u_first;
uniform float u_exposure;  ///< 2^stops, as the frame is shown.

#include "downsample.glsl"
#include "../found.glsl"

void main() {
    const ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size  = imageSize(u_dst);
    if (any(greaterThanEqual(texel, size)) || chainUnread()) return;

    const DownsampleGroups groups = downsampleGroups(u_src, (vec2(texel) + 0.5) / vec2(size));
    const vec3 filtered = u_first == 1 ? karisAverage(groups, u_exposure) : downsample13(groups);
    imageStore(u_dst, texel, vec4(filtered, 1.0));
}

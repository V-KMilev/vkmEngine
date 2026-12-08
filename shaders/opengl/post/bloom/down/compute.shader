/** Bloom's downsample, Jimenez's 13-tap filter, one level per dispatch. The first (u_karis = 1) drops a group that is no number, soft-knee thresholds the rest and Karis-averages them as the frame is exposed, so that one firefly cannot bloom the screen nor a NaN spread down the chain. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = BLOOM_SLOT_SOURCE) uniform sampler2D u_src;
layout(binding = 0, rgba16f) uniform writeonly image2D u_dst;

uniform int   u_karis;
uniform float u_threshold;
uniform float u_knee;
uniform float u_exposure;  ///< 2^stops the frame is shown at.

#include "downsample.glsl"

/// Soft-knee prefilter: the bright part of @p c, by its brightest channel as the frame shows it.
vec3 softKnee(vec3 c) {
    float brightness = max(c.r, max(c.g, c.b)) * u_exposure;
    vec3  curve = vec3(u_threshold - u_knee, 2.0 * u_knee, 0.25 / u_knee);
    float soft  = clamp(brightness - curve.x, 0.0, curve.y);
    soft = soft * soft * curve.z;
    float contribution = max(soft, brightness - u_threshold) / max(brightness, 1e-4);
    return c * contribution;
}

void main() {
    const ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size  = imageSize(u_dst);
    if (any(greaterThanEqual(texel, size))) return;

    DownsampleGroups groups = downsampleGroups(u_src, (vec2(texel) + 0.5) / vec2(size));

    vec3 result;
    if (u_karis == 1) {
        for (int n = 0; n < 5; ++n) groups.g[n] = softKnee(chainEntry(groups.g[n]));
        result = karisAverage(groups, u_exposure);
    } else {
        result = downsample13(groups);
    }

    imageStore(u_dst, texel, vec4(max(result, vec3(0.0)), 1.0));
}

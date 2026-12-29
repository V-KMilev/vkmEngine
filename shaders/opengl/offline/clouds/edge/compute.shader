/** What frays the edges of the clouds: Worley noise in two sizes. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = 0, r8) uniform writeonly image3D u_edge;

uniform int u_slice;

#include "tiling_noise.glsl"

void main() {
    ivec3 texel = ivec3(gl_GlobalInvocationID.x, u_slice, gl_GlobalInvocationID.y);
    vec3  at    = (vec3(texel) + 0.5) / vec3(imageSize(u_edge));
    imageStore(u_edge, texel, vec4(0.6 * worleyNoise(at * 12.0, 12) + 0.4 * worleyNoise(at * 26.0, 26)));
}

/** The body of the clouds, from their foot to their top: billows (Worley) cut out of a soft noise. It tiles across but not in height. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = 0, r8) uniform writeonly image3D u_body;

uniform int u_slice;  ///< The height drawn.

#include "tiling_noise.glsl"

const int CELLS = 8;

void main() {
    ivec3 texel = ivec3(gl_GlobalInvocationID.x, u_slice, gl_GlobalInvocationID.y);
    ivec3 size  = imageSize(u_body);
    vec3  at    = (vec3(texel) + 0.5) / vec3(size);
    // In cells of the largest noise, as high as they are wide.
    vec3  p     = vec3(at.x * float(CELLS), 1.0 + at.y * (CLOUD_TOP - CLOUD_FOOT) * float(CELLS) / CLOUD_BODY_TILE, at.z * float(CELLS));

    float soft = 0.03
        + 0.5    * valueNoise(p, CELLS)
        + 0.25   * valueNoise(p * 2.0 + 0.5, CELLS * 2)
        + 0.125  * valueNoise(p * 4.0 + 0.25, CELLS * 4)
        + 0.0625 * valueNoise(p * 8.0 + 0.75, CELLS * 8);
    // 15 cells where the soft noise has 8.
    float gaps = 0.62 * (1.0 - worleyNoise(p * (15.0 / 8.0), 15));
    imageStore(u_body, texel, vec4(clamp((soft - gaps) / (1.0 - gaps), 0.0, 1.0)));
}

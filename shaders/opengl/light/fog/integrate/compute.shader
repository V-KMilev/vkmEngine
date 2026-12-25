/** Froxel fog, scattering integration: per froxel column, a front-to-back march of the in-scattered light and the transmittance (Hillaire's energy-conserving slice integration). */

#include "depth.glsl"
#include "camera.glsl"

layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE, local_size_z = 1) in;

layout(binding = 0, rgba16f) uniform readonly  image3D u_scatter;     ///< rgb in-scattering, a extinction.
layout(binding = 1, rgba16f) uniform writeonly image3D u_integrated;  ///< rgb the scattering so far, a transmittance.

uniform float u_fogDepth;  ///< The view depth the slices reach.

void main() {
    ivec3 dims = imageSize(u_scatter);
    ivec2 col  = ivec2(gl_GlobalInvocationID.xy);
    if (col.x >= dims.x || col.y >= dims.y) return;

    // The column's ray crosses the slices at an angle, so it runs this much further through each.
    float rayPerDepth = rayPerViewDepth((vec2(col) + 0.5) / vec2(dims.xy));

    vec3  accum         = vec3(0.0);
    float transmittance = 1.0;
    float prevDepth     = u_camera.zNear;

    for (int z = 0; z < dims.z; ++z) {
        vec4  s         = imageLoad(u_scatter, ivec3(col, z));
        float thisDepth = sliceToViewDepth(float(z) + 1.0, u_camera.zNear, u_fogDepth, float(dims.z));
        float stepLen   = (thisDepth - prevDepth) * rayPerDepth;
        prevDepth       = thisDepth;

        float extinction = max(s.a, 1e-6);
        float sliceT     = exp(-extinction * stepLen);
        vec3  sliceScat  = (s.rgb - s.rgb * sliceT) / extinction;

        accum         += transmittance * sliceScat;
        transmittance *= sliceT;

        imageStore(u_integrated, ivec3(col, z), vec4(accum, transmittance));
    }
}

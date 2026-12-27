/** Froxel fog, scattering integration: per froxel column, a front-to-back march of the in-scattered light and the transmittance (Hillaire's energy-conserving slice integration), of all the air and beside it of the fog alone that lies under a roof too (GLFogVolume). */

#include "depth.glsl"
#include "camera.glsl"

layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE, local_size_z = 1) in;

layout(binding = 0, rgba16f) uniform readonly  image3D u_scatter;     ///< rgb in-scattering, a extinction.
layout(binding = 1, rgba16f) uniform writeonly image3D u_integrated;  ///< rgb the scattering so far, a transmittance.

void main() {
    ivec3 dims = imageSize(u_scatter);
    ivec2 col  = ivec2(gl_GlobalInvocationID.xy);
    if (col.x >= dims.x || col.y >= dims.y) return;

    // The column's ray crosses the slices at an angle, so it runs this much further through each.
    float rayPerDepth = rayPerViewDepth((vec2(col) + 0.5) / vec2(dims.xy));

    vec4  whole     = vec4(0.0, 0.0, 0.0, 1.0);
    vec4  indoors   = vec4(0.0, 0.0, 0.0, 1.0);
    float prevDepth = FOG_FIRST;

    for (int z = 0; z < FOG_SLICES; ++z) {
        vec4  all       = imageLoad(u_scatter, ivec3(col, z));
        vec4  inside    = imageLoad(u_scatter, ivec3(col, z + FOG_SLICES));
        float thisDepth = fogSliceToViewDepth(float(z) + 1.0);
        float stepLen   = (thisDepth - prevDepth) * rayPerDepth;
        prevDepth       = thisDepth;

        // All of the air takes the light on its way to the eye, whichever part scattered it.
        float extinction = max(all.a, 1e-6);
        float sliceT     = exp(-extinction * stepLen);
        float arrives    = whole.a * (1.0 - sliceT) / extinction;

        whole.rgb   += arrives * all.rgb;
        whole.a     *= sliceT;
        indoors.rgb += arrives * inside.rgb;
        indoors.a   *= exp(-inside.a * stepLen);

        imageStore(u_integrated, ivec3(col, z), whole);
        imageStore(u_integrated, ivec3(col, z + FOG_SLICES), indoors);
    }
}

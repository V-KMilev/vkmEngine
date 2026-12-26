/** The aerial-perspective volume (Hillaire 2020, section 5.4): for each froxel, the sky's air between the eye and it, as its light toward the eye (rgb) and mean transmittance (a). A froxel marches from the eye to its depth, in more steps the deeper it lies. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE, local_size_z = 1) in;

layout(binding = BAKE_SLOT_TRANSMITTANCE)   uniform sampler2D u_transmittance;
layout(binding = BAKE_SLOT_MULTISCATTERING) uniform sampler2D u_multiScattering;
layout(binding = 0, rgba16f) uniform writeonly image3D u_aerialPerspective;

uniform vec3  u_sunDir;          ///< Unit, toward the sun.
uniform vec3  u_sunIlluminance;  ///< Above the air, times the sky's intensity as the skybox draws it.
uniform float u_airDepth;        ///< The view depth the slices reach.

#include "depth.glsl"
#include "camera.glsl"
#include "atmosphere.glsl"
#include "weather.glsl"

void main() {
    ivec3 froxel = ivec3(gl_GlobalInvocationID);
    ivec3 size   = imageSize(u_aerialPerspective);
    if (any(greaterThanEqual(froxel, size))) return;

    vec2  uv         = (vec2(froxel.xy) + 0.5) / vec2(size.xy);
    float viewDepth  = aerialSliceToViewDepth(float(froxel.z) + 0.5, float(size.z), u_airDepth);
    vec3  viewDir    = cameraIsPerspective() ? normalize(nearPlaneAt(uv)) : vec3(0.0, 0.0, -1.0);
    float pathLength = viewDepth * rayPerViewDepth(uv);
    vec3 dir = normalize(mat3(u_camera.invView) * viewDir);

    vec3 throughput;
    vec3 light = integrateAir(
        u_transmittance,
        u_multiScattering,
        ATMOSPHERE_EYE,
        dir,
        pathLength,
        2 * (froxel.z + 1),
        false,
        u_sunDir,
        throughput
    );
    float seen = dot(throughput, vec3(1.0 / 3.0));
    // Rain and snow lie in the air like a mist, lit by the cover they fall from.
    float clear = exp(-pathLength * u_weather.snow.y);
    vec3  air   = underCover(u_sunIlluminance * light, 1.0 - seen);
    imageStore(u_aerialPerspective, froxel, vec4(mix(u_closedSky.rgb, air, clear), seen * clear));
}

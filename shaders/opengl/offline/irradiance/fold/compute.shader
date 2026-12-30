/** Irradiance volume: makes a probe's surfels (shaders/opengl/offline/irradiance/surfel.glsl) of the rays it was drawn with, a square of them to each. A surfel lies where the ray through its middle lands. It emits the mean of what all its rays see, so that a thing thinner than a surfel gives each probe its share, and it bounces the mean color of the surfaces they see. */

layout(local_size_x = GROUP_FOLD, local_size_y = GROUP_FOLD) in;

#include "../surfel.glsl"

layout(binding = RELIGHT_SLOT_SURFELS) uniform usampler2D u_rays;

layout(binding = 0, rgba32ui) uniform writeonly uimage2D u_surfels;

uniform int   u_raysAcross;  ///< Rays along a surfel's edge, an odd count.
uniform ivec2 u_tile;        ///< Where the probe's tile begins in the atlas.

void main() {
    const ivec2 at    = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 first = at * u_raysAcross;

    vec3  emission = vec3(0.0);
    vec4  bounce   = vec4(0.0);  // its material AO in alpha
    float surfaces = 0.0;
    for (int y = 0; y < u_raysAcross; ++y) {
        for (int x = 0; x < u_raysAcross; ++x) {
            const Surfel ray = unpackSurfel(texelFetch(u_rays, first + ivec2(x, y), 0));
            emission += ray.emission;
            if (ray.distance <= 0.0) continue;
            bounce   += vec4(ray.bounce, ray.ao);
            surfaces += 1.0;
        }
    }
    bounce /= max(surfaces, 1.0);

    Surfel surfel = unpackSurfel(texelFetch(u_rays, first + u_raysAcross / 2, 0));
    surfel.bounce   = bounce.rgb;
    surfel.ao       = bounce.a;
    surfel.emission = emission / float(u_raysAcross * u_raysAcross);
    imageStore(u_surfels, u_tile + at, packSurfel(surfel));
}

/** The pattern of where clouds stand (u_cloudCover of clouds.glsl): value noise in three sizes, the largest apart from the two smaller. Beside it lies a slice of the clouds' body, for their shade. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = 0, rgba8) uniform writeonly image2D u_cover;

layout(binding = CLOUD_SLOT_BODY) uniform sampler3D u_body;

#include "clouds.glsl"
#include "tiling_noise.glsl"

void main() {
    ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    vec2  at    = (vec2(texel) + 0.5) / vec2(imageSize(u_cover));
    float large = 0.55 * valueNoise(vec3(at * 16.0, 4.2), 16);
    float small = 0.30 * valueNoise(vec3(at * 35.0, 14.5), 35) + 0.15 * valueNoise(vec3(at * 75.0, 22.7), 75);
    float body  = textureLod(u_body, vec3(at * CLOUD_COVER_TILE / CLOUD_BODY_TILE, CLOUD_SHADE_AT).xzy, 0.0).r;
    imageStore(u_cover, texel, vec4(large, small, body, 0.0));
}

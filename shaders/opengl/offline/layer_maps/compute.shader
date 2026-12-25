/** One level of one layer of an array of maps (GLLayerMaps), from the two maps that share its texels, each read at the matching level. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = LAYER_SLOT_COPY_FIRST) uniform sampler2DArray u_first;    ///< The albedo map, or for LAYER_COPY_SURFACE the normal map.
layout(binding = LAYER_SLOT_COPY_SECOND) uniform sampler2DArray u_second;  ///< Occlusion, roughness and metallic, or glTF's map, which has them in the same channels but no occlusion.
layout(binding = 0, rgba8) uniform writeonly image2DArray u_dst;

uniform int   u_copy;         ///< A LAYER_COPY_*: what is written.
uniform int   u_layer;        ///< The array layer written.
uniform int   u_firstLayer;   ///< The first map's layer in its page; below 0 where there is none.
uniform int   u_secondLayer;  ///< The second map's, the same.
uniform float u_firstLod;     ///< The first map's level whose texels match the level written.
uniform float u_secondLod;    ///< The second map's, the same.

#include "color.glsl"

void main() {
    const ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 size  = imageSize(u_dst).xy;
    if (any(greaterThanEqual(texel, size))) return;

    // What a map the material lacks leaves: its factors alone, and a normal straight up.
    const vec2 uv     = (vec2(texel) + 0.5) / vec2(size);
    vec4       first  = u_copy == LAYER_COPY_SURFACE ? vec4(0.5) : vec4(1.0);
    vec4       second = vec4(1.0);
    if (u_firstLayer >= 0) first = textureLod(u_first, vec3(uv, float(u_firstLayer)), u_firstLod);
    if (u_secondLayer >= 0) second = textureLod(u_second, vec3(uv, float(u_secondLayer)), u_secondLod);

    vec4 value = vec4(first.rg, second.gb);
    // The color array is sampled through an sRGB view, which an image cannot be written as.
    if (u_copy == LAYER_COPY_LAYER_COLOR) value = vec4(linearToSrgb(first.rgb), second.r);
    if (u_copy == LAYER_COPY_DECAL_COLOR) value = vec4(linearToSrgb(first.rgb), first.a);
    imageStore(u_dst, ivec3(texel, u_layer), value);
}

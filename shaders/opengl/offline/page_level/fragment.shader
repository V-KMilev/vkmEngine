/** A rectangle of a level of one layer of a texture page, drawn from the level above (GLTexturePages::build): each texel the mean of the area under it, in linear light. */
out vec4 FragColor;

layout(binding = PAGE_SLOT_LEVEL_SOURCE) uniform sampler2DArray u_source;  ///< The level above alone, a view of it.

uniform int  u_layer;  ///< The layer read.
uniform bool u_srgb;   ///< Whether the mean is written as sRGB bytes, which the view decodes.

#include "color.glsl"

/// What share of texel @p at lies over each of the three texels from 2 * @p at on, across a side of @p above texels made half as many, rounded down.
vec3 shares(int at, int above) {
    if (above == 1) return vec3(1.0, 0.0, 0.0);
    if (above % 2 == 0) return vec3(0.5, 0.5, 0.0);
    int made = above / 2;
    return vec3(made - at, made, at + 1) / float(above);
}

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    ivec2 above = textureSize(u_source, 0).xy;
    vec3 across = shares(at.x, above.x);
    vec3 down   = shares(at.y, above.y);
    vec4 mean   = vec4(0.0);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            // A share of none may be of a texel past the side.
            float share = across[x] * down[y];
            if (share > 0.0) mean += share * texelFetch(u_source, ivec3(2 * at + ivec2(x, y), u_layer), 0);
        }
    }
    FragColor = u_srgb ? vec4(linearToSrgb(mean.rgb), mean.a) : mean;
}

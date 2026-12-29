/** Up to where a place of a tile is ground, and not what covers it: some way over the lowest top nearby, and more the farther off that is, as the ground slopes. Along X, then along Z. */

#include "snow_tile.glsl"

layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = 0, r32f) uniform writeonly image2D u_out;

uniform int u_along;  ///< 0 for X, 1 for Z.

const float OVER   = 0.5;  ///< What stands no higher than this over the ground, such as a step, is ground too, in meters.
const float SLOPES = 0.5;  ///< And so much more for each meter that the ground is off.

void main() {
    const ivec2 at   = ivec2(gl_GlobalInvocationID.xy);
    const int   edge = SNOW_TILE + 2 * SNOW_BLOWN;
    if (max(at.x, at.y) >= edge) return;
    const ivec2 way = u_along == 0 ? ivec2(1, 0) : ivec2(0, 1);
    float least = -SNOW_NONE;
    for (int i = -SNOW_BLOWN; i <= SNOW_BLOWN; ++i) {
        const ivec2 to    = clamp(at + i * way, ivec2(0), ivec2(edge - 1));
        const float there = u_along == 0 ? texelFetch(u_tops, to, 0).r : texelFetch(u_level, to, 0).r;
        if (there > SNOW_NONE) least = min(least, there + SLOPES * SNOW_TEXEL * float(abs(i)));
    }
    imageStore(u_out, at, vec4(least + (u_along == 0 ? 0.0 : OVER)));
}

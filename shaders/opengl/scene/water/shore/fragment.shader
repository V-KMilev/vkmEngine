/** The water's shore captured, the scene seen straight down in two draws. Under the water the topmost face a texel, turned up holding how far under and turned away (inside something) 0; over it the lowest, turned up (a top whose inside the surface is in) 0; together they see a post on a seabed and one under a roof. */

#include "waves.glsl"

in vec3 vWorld;

layout(binding = WATER_SLOT_SHORE_WATER) uniform sampler2D u_water;  ///< The water's height above its rest, from the shore water pass.
uniform float u_level;     ///< Where the water rests.
uniform vec4  u_area;      ///< The shore's square (shoreUV).
uniform int   u_drawOver;  ///< 1 for the draw over the water, 0 for the one under it.

layout(location = 0) out float outUnder;  ///< Meters under the water; SHORE_NOTHING where nothing says.

void main() {
    const vec2  uv    = shoreUV(vWorld.xz, u_area);
    const float water = u_level + texture(u_water, uv).r;
    if (u_drawOver == 1) {
        if (vWorld.y < water) discard;
        outUnder = gl_FrontFacing ? 0.0 : SHORE_NOTHING;
    } else {
        if (vWorld.y > water) discard;
        outUnder = gl_FrontFacing ? water - vWorld.y : 0.0;
    }
}

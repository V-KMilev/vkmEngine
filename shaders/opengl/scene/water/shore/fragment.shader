/** The water's shore captured, the scene seen straight down in two draws. Under the water the topmost face a texel, turned up holding how far under and turned away (inside something) 0; over it the lowest, turned up (a top whose inside the surface is in) 0; together they see a post on a seabed and one under a roof. */

#include "waves.glsl"

in vec3 vWorld;

layout(binding = WATER_SLOT_SHORE_WATER) uniform sampler2D u_water;  ///< The water's height above its rest, from the shore water pass.
uniform float u_level;     ///< Where the water rests.
uniform vec4  u_area;      ///< The shore's square (shoreUV).
uniform mat4  u_shoreVP;   ///< Looking straight down over the shore's square.
uniform int   u_drawOver;  ///< 1 for the draw over the water, 0 for the one under it.

layout(location = 0) out float outUnder;  ///< Meters under the water; SHORE_NOTHING where nothing says.

const float SHORE_TOUCH = 0.001;  ///< Meters between two faces that count as lying on each other.

void main() {
    const vec2  uv     = shoreUV(vWorld.xz, u_area);
    const float water  = u_level + texture(u_water, uv).r;
    const bool  over   = u_drawOver == 1;
    const bool  inside = gl_FrontFacing == over;
    if (over ? vWorld.y < water : vWorld.y > water) discard;
    outUnder = inside ? 0.0 : over ? SHORE_NOTHING : water - vWorld.y;
    // A wall's foot lies on the floor's top: the face that the surface is inside of is drawn nearer the water, so it wins whichever comes first.
    const float nearer = inside ? (over ? -SHORE_TOUCH : SHORE_TOUCH) : 0.0;
    gl_FragDepth = (u_shoreVP * vec4(vWorld.x, vWorld.y + nearer, vWorld.z, 1.0)).z;
}

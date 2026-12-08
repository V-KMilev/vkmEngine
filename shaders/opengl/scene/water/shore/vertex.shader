/** The scene seen from above the water for its shore, as world points. SKINNED poses each first. */
layout(location = ATTR_POSITION) in vec3 aPos;
#include "instancing.glsl"

uniform mat4 u_shoreVP;  ///< Looking straight down over the shore's square.

out vec3 vWorld;

void main() {
    const vec4 world = instanceWorldPosition();
    vWorld      = world.xyz;
    gl_Position = u_shoreVP * world;
}

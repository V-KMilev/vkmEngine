/** Depth into the light's clip space, the caster's model matrix by instance index. SKINNED poses it first. */
layout(location = ATTR_POSITION) in vec3 aPos;
#include "instancing.glsl"

uniform mat4 u_lightVP;

void main() {
    gl_Position = u_lightVP * instanceWorldPosition();
}

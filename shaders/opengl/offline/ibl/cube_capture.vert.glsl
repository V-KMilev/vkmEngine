/** The IBL bake's cube-capture vertex stage: the unit cube, drawn once per face with the face's u_view. vLocalPos is the capture direction. */

#include "unit_cube.glsl"

uniform mat4 u_projection;
uniform mat4 u_view;

out vec3 vLocalPos;

void main() {
    vLocalPos = unitCubeCorner();
    gl_Position = u_projection * u_view * vec4(vLocalPos, 1.0);
}

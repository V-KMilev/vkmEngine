/** A projected decal's unit cube, [-0.5, 0.5]; the fragment stage tests the surface under each pixel. */
#include "camera.glsl"
#include "unit_cube.glsl"

uniform mat4 u_model;

void main() {
    gl_Position = u_camera.viewProjection * u_model * vec4(unitCubeCorner(), 1.0);
}

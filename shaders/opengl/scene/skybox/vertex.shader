/** The sky's unit cube centered on the camera at the far plane, where GLDepth::EYE_TEST_EQUAL passes it only where depth still holds the clear. u_skyProjection is perspective even for an orthographic camera, whose parallel rays would see one direction of sky. */
#include "camera.glsl"
#include "unit_cube.glsl"

uniform mat4 u_skyProjection;

out vec3 vDir;

void main() {
    vDir = unitCubeCorner();
    mat4 rotView = mat4(mat3(u_camera.view));
    vec4 pos = u_skyProjection * rotView * vec4(vDir, 1.0);
    gl_Position = vec4(pos.xy, FAR_DEPTH * pos.w, pos.w);
}

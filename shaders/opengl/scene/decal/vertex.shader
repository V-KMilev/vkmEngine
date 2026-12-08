/** Every decal's box in one draw, an instance a decal: instances draw in order, so a newer decal blends over the older. */
#include "camera.glsl"
#include "unit_cube.glsl"

#define DECAL_BOXES
#include "decals.glsl"

flat out uint vDecal;

void main() {
    const uint  decal = uint(gl_InstanceID);
    const Decal d     = b_decals[decal];
    vDecal = decal;
    // A gap lands on nothing: every corner past the clip volume, so its box makes no fragment.
    if (d.landsOn == 0u) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    // A mirroring box turns the cube inside out; the cube mirrored onto itself turns it back, so the draw culls its front faces still.
    vec3 corner = unitCubeCorner();
    if (determinant(mat3(d.toBox[0].xyz, d.toBox[1].xyz, d.toBox[2].xyz)) < 0.0) corner.x = -corner.x;
    gl_Position = u_camera.viewProjection * vec4(decalWorldOf(d, corner), 1.0);
}

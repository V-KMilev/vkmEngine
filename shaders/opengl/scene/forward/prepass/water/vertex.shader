/** Water's depth and G-buffer normal, placed as forward/water is: on its grid while it takes waves (water_grid.glsl). */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
#include "instancing.glsl"
#include "camera.glsl"
#include "viewmodel.glsl"
#include "waves.glsl"
#include "water_grid.glsl"

out vec3 vViewNormal;
flat out uint vFade;     ///< How the eye's draw fades it (fade.glsl).
flat out uint vLandsOn;  ///< None: no decal lands on water.

invariant gl_Position;

void main() {
    const uint object = waterObject();
    const mat4 model  = b_models[object];
    vec4 worldPos = waterPlace();

    // The fragment stage normalizes.
    vec3      worldN = normalMatrix(model) * aNormal;
    WavePoint water;
    if (moveWater(objectWaterBody(object), worldPos, water) > 0.0) {
        worldN = cross(water.alongZ, water.alongX);
    }
    vViewNormal = mat3(u_camera.view) * worldN;
    vFade       = onWaterGrid() ? 0u : instanceFade();
    vLandsOn    = 0u;

    gl_Position = waterClip(worldPos);
}

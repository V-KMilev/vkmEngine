/** The depth and G-buffer prepass. Position is bit-identical to the forward stage's (the same math, invariant), so that depth matches under GLDepth::EYE_TEST_EQUAL; SKINNED poses position and normal first. */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
#include "instancing.glsl"
#include "camera.glsl"
#include "viewmodel.glsl"
#ifndef SKINNED
#include "snow_surface.glsl"
#endif

out vec3 vViewNormal;
flat out uint vFade;     ///< How the eye's draw fades it (fade.glsl).
flat out uint vLandsOn;  ///< Which decals land on it (objectLandsOn).

invariant gl_Position;

void main() {
#ifndef SKINNED
    if (onSnow()) {
        vec4 place;
        vec3 N;
        const bool drawn = snowPlace(place, N);
        vViewNormal = mat3(u_camera.view) * N;
        vFade       = 0u;
        vLandsOn    = 0u;
        gl_Position = clipOnLayer(false, vec4(point.place, 1.0));
        return;
    }
#endif
    const mat4 model = instanceModel();
    vec4 worldPos = instanceWorldPosition();
#ifdef SKINNED
    vec3 normal = mat3(skinMatrix(instanceSkinBase())) * aNormal;
#else
    vec3 normal = aNormal;
#endif

    // The fragment stage normalizes.
    vec3 worldN = normalMatrix(model) * normal;
    vViewNormal = mat3(u_camera.view) * worldN;
    vFade       = instanceFade();
    vLandsOn    = objectLandsOn(instanceObject());

    gl_Position = eyeClip(worldPos);
}

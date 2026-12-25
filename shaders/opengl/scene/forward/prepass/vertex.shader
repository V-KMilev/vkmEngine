/** The depth and G-buffer prepass. Position is bit-identical to the forward stage's (the same math, invariant), so that depth matches under GLDepth::EYE_TEST_EQUAL; SKINNED poses position and normal first. */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
#include "instancing.glsl"
#include "camera.glsl"
#include "viewmodel.glsl"

out vec3 vViewNormal;
flat out uint vFade;     ///< How the eye's draw fades it (fade.glsl).
flat out uint vLandsOn;  ///< Which decals land on it (objectLandsOn).

invariant gl_Position;

void main() {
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

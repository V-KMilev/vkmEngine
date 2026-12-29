/** The irradiance volume's surfels: the scene as GLSceneCapture batches it. */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
layout(location = ATTR_UV) in vec2 aUV;

#include "instancing.glsl"
#include "material.glsl"
#include "camera.glsl"

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;
flat out vec3 vTint;  ///< What its albedo is multiplied by (objectColor).

void main() {
    const vec4 worldPos = instanceWorldPosition();
    vWorldPos   = worldPos.xyz;
    vNormal     = normalize(normalMatrix(instanceModel()) * aNormal);
    vUV         = materialUV(aUV);
    vTint       = objectColor(instanceObject());
    if (u_material.boxMapping > 0.0) {
        vec3 faceTangent;
        vUV = materialUV(boxUV(instanceModel(), objectStays(instanceObject()), aPos, aNormal, faceTangent));
    }
    gl_Position = u_camera.viewProjection * worldPos;
}

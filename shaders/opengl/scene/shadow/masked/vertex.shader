/** A caster cut by its alpha: depth's projection, and the UV the fragment stage cuts by. SKINNED poses it first. */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
layout(location = ATTR_UV) in vec2 aUV;
#include "instancing.glsl"
#include "material.glsl"

uniform mat4 u_lightVP;

out vec2 vUV;
flat out uint vCaster;  ///< The object drawn, so that each transparent caster has its own dither.

void main() {
    vUV     = materialUV(aUV);
#ifndef SKINNED
        // Box-mapped, as the forward pass reads it, so that the shadow is cut where the surface is.
    if (u_material.boxMapping > 0.0) {
        vec3 faceTangent;
        vUV = materialUV(boxUV(instanceModel(), objectStays(instanceObject()), aPos, aNormal, faceTangent));
    }
#endif
    vCaster = instanceObject();
    gl_Position = u_lightVP * instanceWorldPosition();
}

/** The forward vertex stage. SKINNED poses position, normal and tangent by the bone palette first. */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
layout(location = ATTR_UV) in vec2 aUV;
layout(location = ATTR_TANGENT) in vec4 aTangent;  ///< xyz the tangent, w the handedness.
#ifndef SKINNED
layout(location = ATTR_LIGHTMAP_UV) in vec2 aLightmapUV;  ///< The static layout's alone.
#endif
#include "instancing.glsl"
#include "camera.glsl"
#include "viewmodel.glsl"
#include "material.glsl"
#ifdef BAKED
#include "lightmap.glsl"
#endif
#ifdef DEEP_SNOW
#include "snow_surface.glsl"
#endif

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;
out vec3 vTangent;
out float vHandedness;        ///< The fragment rebuilds B from it.
flat out uint vViewmodel;     ///< Drawn through the viewmodel projection: its lights are found by vWorldPos.
flat out uint vFade;          ///< How the eye's draw fades it (fade.glsl).
flat out uint vLandsOn;       ///< Which decals land on it (objectLandsOn).
flat out vec3 vTint;          ///< What its albedo is multiplied by (objectColor).
flat out uint vHoldsWater;    ///< Whether puddles stand on it (objectHoldsWater).
#ifdef DEEP_SNOW
out float vSnowDeep;          ///< How deep the snow is that lies here over the ground, in meters, -1 on a mesh.
#endif
#ifdef BAKED
out vec2      vLightmapUV;    ///< Where in its lightmap page.
flat out int  vLightmapPage;  ///< Which page, -1 for none.
#endif

// Bit-exact with the depth prepass, so that the two agree under GLDepth::EYE_TEST_EQUAL.
invariant gl_Position;

#ifdef DEEP_SNOW
void layOutSnow() {
    const SnowPoint point = snowPlace();
    vWorldPos   = point.place;
    vNormal     = point.N;
    vSnowDeep   = point.deep;
    vUV         = vec2(0.0);
    vTangent    = vec3(1.0, 0.0, 0.0);
    vHandedness = 1.0;
    vViewmodel  = 0u;
    vFade       = snowFade();
    vLandsOn    = 0u;
    vTint       = vec3(1.0);
    vHoldsWater = 0u;
    gl_Position = clipOnLayer(false, vec4(point.place, 1.0));
}
#endif

void main() {
#ifdef DEEP_SNOW
    if (onSnow()) {
        layOutSnow();
        return;
    }
    vSnowDeep = -1.0;
#endif
    const mat4 model = instanceModel();
    vec4 worldPos = instanceWorldPosition();
#ifdef SKINNED
    const mat3 skin3   = mat3(skinMatrix(instanceSkinBase()));
    vec3       normal  = skin3 * aNormal;
    vec3       tangent = skin3 * aTangent.xyz;
#else
    vec3 normal  = aNormal;
    vec3 tangent = aTangent.xyz;
#endif
    vNormal = normalize(normalMatrix(model) * normal);

    // A surface direction, so the model matrix, not the normal matrix.
    vTangent = normalize(mat3(model) * tangent);
    // A mirroring model turns the cross product the fragment rebuilds B with, so it turns the sign.
    vHandedness = aTangent.w * sign(determinant(mat3(model)));

    vUV   = materialUV(aUV);
#ifndef SKINNED
    if (u_material.boxMapping > 0.0) {
        vec3 faceTangent;
        vUV         = materialUV(boxUV(model, objectStays(instanceObject()), aPos, aNormal, faceTangent));
        vTangent    = normalize(mat3(model) * faceTangent);
        vHandedness = sign(determinant(mat3(model)));
    }
#endif
    vWorldPos  = worldPos.xyz;
    vViewmodel = instanceIsViewmodel() ? 1u : 0u;
    vFade      = instanceFade();
    vLandsOn   = objectLandsOn(instanceObject());
    vTint      = objectColor(instanceObject());
    vHoldsWater = u_weather.rain.z > 0.0 && objectHoldsWater(instanceObject()) ? 1u : 0u;

#ifdef BAKED
    vLightmapUV   = vec2(0.0);
    vLightmapPage = -1;
    if (u_lightmapLayers > 0) {
        const ObjectLightmap lightmap = b_lightmaps[instanceObject()];
        vLightmapUV   = pageUV(lightmap, aLightmapUV);
        vLightmapPage = lightmap.page.x;
    }
#endif

    gl_Position = eyeClip(worldPos);
}

/** Water's surface. One with waves is drawn on its grid (water_grid.glsl) and moved by its share of the scene's, its maps laid in world space with v along +Z, so B = -cross(N, T). */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
layout(location = ATTR_UV) in vec2 aUV;
layout(location = ATTR_TANGENT) in vec4 aTangent;  ///< xyz the tangent, w the handedness.
#include "instancing.glsl"
#include "camera.glsl"
#include "viewmodel.glsl"
#include "material.glsl"
#include "waves.glsl"
#include "water_grid.glsl"

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;
out vec3 vTangent;
out float vHandedness;     ///< The fragment rebuilds B from it.
out vec2  vRest;           ///< Where the water rests, where the fragment reads its ripples and reach.
out float vHeight;         ///< How high the waves have lifted it.
out vec3  vAlongX;         ///< The waves' tangents there: the pixel's frame and squeeze.
out vec3  vAlongZ;
out float vLingering;      ///< The foam a crest left there (lingeringFoam).
flat out uint vViewmodel;  ///< Drawn through the viewmodel projection: its lights are found by vWorldPos.
flat out uint vFade;       ///< How the eye's draw fades it (fade.glsl).
flat out uint vBody;       ///< Its Water's place in b_waterBodies.
flat out vec3 vTint;       ///< What its albedo is multiplied by (objectColor).

// Bit-exact with the depth prepass, so that the two agree under GLDepth::EYE_TEST_EQUAL.
invariant gl_Position;

void main() {
    const uint object = waterObject();
    const mat4 model  = b_models[object];
    vec4 worldPos = waterPlace();
    vNormal = normalize(normalMatrix(model) * aNormal);

    // A surface direction, so the model matrix, not the normal matrix.
    vTangent = normalize(mat3(model) * aTangent.xyz);
    // A mirroring model turns the cross product the fragment rebuilds B with, so it turns the sign.
    vHandedness = aTangent.w * sign(determinant(mat3(model)));

    vUV        = materialUV(aUV);
    vRest      = worldPos.xz;
    vHeight    = 0.0;
    vAlongX    = vec3(1.0, 0.0, 0.0);
    vAlongZ    = vec3(0.0, 0.0, 1.0);
    vLingering = 0.0;
    vBody      = objectWaterBody(object);
    WavePoint   water;
    const float share = moveWater(vBody, worldPos, water);
    if (share > 0.0) {
        vUV          = wavesUV(vRest);
        vNormal      = normalize(cross(water.alongZ, water.alongX));
        vTangent     = normalize(water.alongX);
        vHandedness  = -1.0;
        vHeight      = water.offset.y;
        vAlongX      = water.alongX;
        vAlongZ      = water.alongZ;
        vLingering   = max(lingeringFoam(vRest), surgeFoam(vRest)) * share;
    }
    vWorldPos  = worldPos.xyz;
    vViewmodel = !onWaterGrid() && instanceIsViewmodel() ? 1u : 0u;
    vFade      = onWaterGrid() ? 0u : instanceFade();
    vTint      = objectColor(object);

    gl_Position = waterClip(worldPos);
}

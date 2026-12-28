/** Irradiance volume: what a probe sees, kept as surfaces to light (shaders/opengl/offline/irradiance/surfel.glsl). Drawn a cube face at a time with culling off, so that a probe inside a solid sees the back of what encloses it; a double-sided material's back is a surface. The geometric normal alone, as a normal map averages away over a texel this coarse. */

#include "surface.glsl"
#include "camera.glsl"
#include "../surfel.glsl"

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
flat in vec3 vTint;

uniform int u_doubleSided;

layout(location = OUT_COLOR) out uvec4 SurfelOut;

void main() {
    if (u_material.type == MAT_ALPHA_MASK && sampledOpacity(vUV) < u_material.alphaCutoff) discard;

    Surfel surfel;
    surfel.distance = length(vWorldPos - u_camera.cameraPosition.xyz);
    if (!gl_FrontFacing && u_doubleSided == 0) {
        surfel.bounce   = vec3(0.0);
        surfel.ao       = 0.0;
        surfel.normal   = vec3(0.0, 0.0, 1.0);
        surfel.distance = -surfel.distance;
        surfel.emission = vec3(0.0);
        SurfelOut = packSurfel(surfel);
        return;
    }

    Surface s = sampleSurface(vUV, vTint);
    surfel.normal = normalize(gl_FrontFacing ? vNormal : -vNormal);
    surfel.ao     = s.ao;
    if (u_material.type == MAT_UNLIT) {
        surfel.bounce   = vec3(0.0);
        surfel.emission = s.albedo + s.emission;
    } else {
        vec3 f0 = surfaceF0(u_material.ior, s.albedo, s.metallic);
        surfel.bounce   = s.albedo * (1.0 - s.metallic) * (1.0 - f0) + f0;
        surfel.emission = s.emission;
    }
    SurfelOut = packSurfel(surfel);
}

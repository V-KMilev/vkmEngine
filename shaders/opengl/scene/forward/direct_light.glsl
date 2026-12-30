/** The direct lights on a forward fragment, each with its attenuation and its shadow, baked or live, reflected by the including program's lobes (lightReflected). */

#include "cluster_grid.glsl"
#include "shadows.glsl"
#include "lightmap.glsl"
#include "shading.glsl"

uniform int u_useClusters;  ///< 1: the cluster's lights and probes; 0: every light and no probe, for an eye without clusters.

/// The cluster of the fragment at @p sh's P; EVERY_LIGHT without clusters.
int clusterOf(Shading sh) {
    if (u_useClusters == 0) return EVERY_LIGHT;
    vec2  uv    = gl_FragCoord.xy / u_camera.viewport;
    float depth = linearizeViewDepth(gl_FragCoord.z, u_camera.invProjection);
    // It is lit where it is, not where its own projection drew it.
    if (sh.viewmodel) {
        uv    = screenUvOf(sh.P);
        depth = viewDepthOf(sh.P);
    }
    return clusterIndex(uv, depth, u_camera.zNear, u_camera.zFar);
}

/// One light's radiance toward the viewer along @p L, by the program's lobes; @p sourceTan, @p Ls and @p sphereNorm as evaluateLight takes them.
vec3 lightReflected(Shading sh, Surface s, vec3 L, vec3 radiance, float sourceTan, vec3 Ls, float sphereNorm);

/// A point or spot of radius r as a sphere (Karis 2013): its lobe points at the sphere's point nearest the mirror ray (@p Ls), renormalized by the (a / a')^2 returned, a' = a + r / 2d.
float sphereLobe(Shading sh, Surface s, Light light, inout vec3 Ls) {
    float sphereR = light.bake.z;
    if (sphereR <= 0.0) return 1.0;
    vec3  toLight = light.position.xyz - sh.P;
    vec3  R       = reflect(-sh.V, sh.N);
    vec3  toRay   = dot(toLight, R) * R - toLight;
    vec3  closest = toLight + toRay * clamp(sphereR / max(length(toRay), 1e-4), 0.0, 1.0);
    Ls = normalize(closest);
    float a     = max(s.roughness * s.roughness, 1e-3);
    float aWide = clamp(a + 0.5 * sphereR / max(length(toLight), 1e-4), 0.0, 1.0);
    return (a / aWide) * (a / aWide);
}

/// Every light of the fragment's cluster, or every light without clusters, on @p s; @p count is how many those were. @p lampRoughness stands in for its roughness under every light but a directional one. Only a surface @p litFromBehind takes a light behind it.
vec3 directLight(Shading sh, Surface s, float lampRoughness, bool litFromBehind, out uint count) {
    const float sunRoughness = s.roughness;
    // The page's texels that a pixel spans are taken outside the branch, where derivatives hold.
#ifdef BAKED
    const bool lightmapped    = sh.lightmapPage >= 0;
    const vec2 lightmapTexels = fwidth(sh.lightmapUV) * vec2(textureSize(u_lightmapPages, 0).xy);
#endif

    vec3 Lo = vec3(0.0);
    count   = 0u;
    for (int i = nextLight(sh.cluster, 0); i < u_lights.lightCount; i = nextLight(sh.cluster, i + 1)) {
        ++count;
        Light light = u_lights.lights[i];
        int   type  = int(light.position.w);

        // Without clusters, a light out of its radius is passed over here, as a cluster leaves it out.
        if (sh.cluster == EVERY_LIGHT && type != LIGHT_DIRECTIONAL) {
            vec3 away = sh.P - light.position.xyz;
            if (dot(away, away) > light.direction.w * light.direction.w) continue;
        }

        vec3  L;
        float atten = punctualAttenuation(light, type, sh.P, 0.0, L);
        if (atten <= 0.0) continue;
        if (!litFromBehind && dot(sh.N, L) <= 0.0) continue;

        // On a fixed mesh a fixed light's shadow is baked; where the bake saw lit, the live map draws what moved, and the sun's thin penumbra stays live.
        const float ndotlGeo   = dot(sh.Ng, L);
        bool        live       = true;
        float       sunBeyond  = 1.0;
        float       visibility = 1.0;
#ifdef BAKED
        const int channel = int(light.bake.x);
        if (lightmapped && channel >= 0) {
            const float baked = lightmapShadow(sh.lightmapUV, sh.lightmapPage, channel, lightmapTexels);
            // The cascaded sun's alone: another fixed directional light has no live map to draw a penumbra with.
            const bool sun = type == LIGHT_DIRECTIONAL && int(light.spot.w) >= 0;
            if (baked < BAKED_LIT && sun && baked > BAKED_DARK) {
                sunBeyond = baked;
            } else if (baked < BAKED_LIT) {
                live       = false;
                visibility = baked;
            }
        }
#endif
        if (live) {
            visibility = surfaceShadow(light, sh.P, sh.Ng, ndotlGeo, sunBeyond, sh.viewmodel);
        }

        // Read last, as most of what the sun does not reach needs no clouds.
        if (type == LIGHT_DIRECTIONAL && visibility > 0.0) visibility *= cloudShade(sh.P, L);
        if (visibility <= 0.0) continue;

        // Micro-shadowing (Chan): the material's AO is the cone a cavity stays open over, so that a grazing light leaves creases dark. Front-lit only.
        float NoLs = dot(sh.N, L);
        if (s.ao < 1.0 && NoLs > 0.0) {
            float micro = clamp(NoLs * inversesqrt(1.0 - min(s.ao, 0.9999)), 0.0, 1.0);
            visibility *= micro * micro;
        }

        s.roughness      = type == LIGHT_DIRECTIONAL ? sunRoughness : lampRoughness;
        vec3  Ls         = L;
        float sphereNorm = sphereLobe(sh, s, light, Ls);

        // spot.z: the tan of a directional's disc, 0 otherwise.
        vec3 radiance = light.color.xyz * light.color.w * atten * visibility;
        Lo += lightReflected(sh, s, L, radiance, light.spot.z, Ls, sphereNorm);
    }
    return Lo;
}

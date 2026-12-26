/** The diffuse light the environment sends a point: the irradiance volume where it covers the point, else the probes', else the sky's irradiance, else a flat floor. Also the share of it that the fixed meshes let reach a surface they roof over. */

#include "constants.glsl"
#include "irradiance_volume.glsl"
#include "probes.glsl"

/// Diffuse irradiance, as radiance (E / PI).
layout(binding = IBL_SLOT_IRRADIANCE) uniform samplerCube u_irradiance;
uniform int   u_hasIBL;        ///< 0 until a sky or an HDR is baked.
uniform float u_iblIntensity;  ///< The sky's strength. The probes and the volume were captured under it.

/// The radiance that lights a frame with no baked environment.
const float FLAT_AMBIENT = 0.03;

/// Multi-bounce occlusion (Jimenez 2016): a brighter surface darkens less in a crease. Never below @p visibility.
vec3 multiBounceOcclusion(float visibility, vec3 albedo) {
    vec3 a =  2.0404 * albedo - 0.3324;
    vec3 b = -4.7951 * albedo + 0.6417;
    vec3 c =  2.7552 * albedo + 0.6903;
    return max(vec3(visibility), ((visibility * a + b) * visibility + c) * visibility);
}

/// The environment's diffuse light at a point, over PI.
struct Ambient {
    vec3  captured;    ///< The sky's, with the probes' over it where their boxes cover the point.
    vec3  irradiance;  ///< captured, with the volume's over it where its box covers the point.
    float inVolume;    ///< The volume's weight where it was read; 0 outside its box.
};

/// The environment's diffuse light around @p n at @p worldPos. @p probes is the probes' light there (probeLight); @p Ng is a surface's geometric normal, zero for a point in the air.
Ambient ambientAt(vec3 worldPos, vec3 Ng, vec3 n, ProbeLight probes) {
    const vec3 sky = u_hasIBL == 1 ? texture(u_irradiance, n).rgb : vec3(FLAT_AMBIENT);
    Ambient ambient;
    ambient.captured   = probes.irradiance + sky * (u_iblIntensity * (1.0 - probes.covered));
    ambient.irradiance = ambient.captured;
    ambient.inVolume   = 0.0;
    if (u_hasIrradianceVolume == 1) {
        // Weighted where it is read, so that a box fitted inside a room covers its walls.
        const vec3 lookup = irradianceVolumeLookup(worldPos, Ng);
        ambient.irradiance = blendIrradianceVolume(ambient.captured, lookup, n);
        ambient.inVolume   = irradianceVolumeWeight(lookup);
    }
    return ambient;
}

/// The share of the environment's diffuse light that reaches a fixed surface whose lightmap texel sees @p texelSky of the sky (lightmapSky): 1 open. Probes' captures already hold the sky they see, so under them it darkens only by the sky they see and the texel does not.
float bakedSkyVisibility(float texelSky, ProbeLight probes, float inVolume) {
    const float seen  = probes.covered > 0.0 ? probes.sky / probes.covered : 0.0;
    const float baked = mix(texelSky, clamp(1.0 - seen + texelSky, 0.0, 1.0), probes.covered);
    return mix(baked, 1.0, inVolume);
}

/// The environment's diffuse light at a point in the air around @p n, with that of @p probes, a bit each.
vec3 environmentIrradiance(uint probes, vec3 worldPos, vec3 n) {
    return ambientAt(worldPos, vec3(0.0), n, probeLight(probes, worldPos, n)).irradiance;
}

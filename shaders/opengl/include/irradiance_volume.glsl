/** The baked irradiance volume: an SH L1 probe grid over a box, for indirect diffuse (GLIrradianceVolume::bindForShading). Without a volume u_hasIrradianceVolume is 0 and the grid's units may be empty, so nothing samples them. */

#include "color.glsl"
#include "constants.glsl"
#include "sh_l1.glsl"  // SH_Y*, SH_A*

layout(binding = IRRADIANCE_SLOT_SH0) uniform sampler3D u_shVolume0;
layout(binding = IRRADIANCE_SLOT_SH1) uniform sampler3D u_shVolume1;
layout(binding = IRRADIANCE_SLOT_SH2) uniform sampler3D u_shVolume2;
layout(binding = IRRADIANCE_SLOT_SH3) uniform sampler3D u_shVolume3;
uniform int   u_hasIrradianceVolume;
uniform vec3  u_ivMin;        ///< The box's least corner, in world space.
uniform vec3  u_ivSize;       ///< The box's size, in world space.
uniform float u_ivIntensity;
uniform float u_ivBlend;      ///< How far inside the box it fades in, in meters.

/// 0 outside the box, 1 from u_ivBlend meters inside every face.
float irradianceVolumeWeight(vec3 worldPos) {
    vec3 toMin = worldPos - u_ivMin;
    vec3 toMax = u_ivMin + u_ivSize - worldPos;
    if (any(lessThan(toMin, vec3(0.0))) || any(lessThan(toMax, vec3(0.0)))) return 0.0;
    vec3  toFace = min(toMin, toMax);
    float d      = min(min(toFace.x, toFace.y), toFace.z);
    return clamp(d / max(u_ivBlend, 1e-4), 0.0, 1.0);
}

const float SURFACE_BIAS = 0.3;  ///< In smallest cell sides.

/// Where a surface reads the volume: off it along its geometric normal @p Ng, so that a floor reads the room above it rather than the probes inside its slab (DDGI's surface bias).
vec3 irradianceVolumeLookup(vec3 worldPos, vec3 Ng) {
    vec3 cell = u_ivSize / vec3(textureSize(u_shVolume0, 0));
    return worldPos + Ng * (SURFACE_BIAS * min(cell.x, min(cell.y, cell.z)));
}

/// Irradiance for normal @p n: the stored radiance convolved by the cosine lobe (Ramamoorthi), plus the zonal term that L1 predicts (ZH3, Roughton et al. 2024), which gives a surface's two sides the contrast L1 alone flattens.
vec3 sampleIrradianceVolume(vec3 worldPos, vec3 n) {
    vec3 uvw = clamp((worldPos - u_ivMin) / max(u_ivSize, vec3(1e-4)), 0.0, 1.0);
    vec3 sh0 = texture(u_shVolume0, uvw).rgb;
    vec3 sh1 = texture(u_shVolume1, uvw).rgb;
    vec3 sh2 = texture(u_shVolume2, uvw).rgb;
    vec3 sh3 = texture(u_shVolume3, uvw).rgb;

    vec3 E = SH_A0 * SH_Y0 * sh0 + SH_A1 * SH_Y1 * (n.y * sh1 + n.z * sh2 + n.x * sh3);

    vec3  axis  = normalize(vec3(luma(sh3), luma(sh1), luma(sh2)) + 1e-6);
    vec3  ratio = abs(sh3 * axis.x + sh1 * axis.y + sh2 * axis.z) / max(sh0, vec3(1e-6));
    vec3  zh3   = sh0 * (0.08 * ratio + 0.6 * ratio * ratio);
    float fz    = dot(axis, n);
    E += SH_A2 * zh3 * (SH_Y20 * (3.0 * fz * fz - 1.0));
    return max(E, vec3(0.0));
}

/// The volume's irradiance over PI at @p worldPos around @p n, at its intensity.
vec3 irradianceVolumeAt(vec3 worldPos, vec3 n) {
    return sampleIrradianceVolume(worldPos, n) / PI * u_ivIntensity;
}

/// @p irradiance with the volume blended over it where it covers @p worldPos. @p scale is the one @p irradiance already has.
vec3 blendIrradianceVolume(vec3 irradiance, vec3 worldPos, vec3 n, float scale) {
    const float w = irradianceVolumeWeight(worldPos);
    if (w <= 0.0) return irradiance;
    return mix(irradiance, irradianceVolumeAt(worldPos, n) * scale, w);
}

/** The BRDF's lobes (GGX and Charlie sheen), their visibility terms, Fresnel and the split-sum energy, for shading and the integral bake. */

#include "constants.glsl"

/// The smoothest perceptual roughness shaded, which keeps distributionGGX's denominator off zero.
const float MIN_ROUGHNESS = 0.045;

/// GGX / Trowbridge-Reitz normal distribution (Karis stable form). @p a is the GGX alpha, perceptual roughness squared. Its peak at MIN_ROUGHNESS is past a half float, so a shader writing it to an HDR target clamps it to HALF_MAX.
float distributionGGX(float NdotH, float a) {
    float a2 = a * a;
    float d  = (NdotH * a2 - NdotH) * NdotH + 1.0;
    return a2 / (PI * d * d);
}

/// Height-correlated Smith visibility, V = G / (4 NoL NoV) (Heitz 2014), of the GGX alpha.
float visSmithCorrelated(float NdotV, float NdotL, float a) {
    float a2 = a * a;
    float gv = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
    float gl = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-5);
}

/// The Charlie sheen distribution (Estevez and Kulla 2017, KHR_materials_sheen), of the sheen lobe's alpha (its roughness squared), held off the needle that a near-zero roughness makes.
float distributionCharlie(float NdotH, float alpha) {
    float invR = 1.0 / max(alpha, 0.07);
    float cos2 = NdotH * NdotH;
    float sin2 = max(1.0 - cos2, 0.0);
    return (2.0 + invR) * pow(sin2, invR * 0.5) / (2.0 * PI);
}

/// The Charlie lobe's shadowing exponent: Estevez and Kulla's fit, as the glTF sample viewer has it.
float sheenLambdaFit(float x, float alpha) {
    float t = (1.0 - alpha) * (1.0 - alpha);
    float a = mix(21.5473, 25.3245, t);
    float b = mix(3.82987, 3.32435, t);
    float c = mix(0.19823, 0.16801, t);
    float d = mix(-1.97760, -1.27393, t);
    float e = mix(-4.32054, -4.85967, t);
    return a / (1.0 + b * pow(x, c)) + d * x + e;
}

float sheenLambda(float cosTheta, float alpha) {
    if (abs(cosTheta) < 0.5) return exp(sheenLambdaFit(cosTheta, alpha));
    return exp(2.0 * sheenLambdaFit(0.5, alpha) - sheenLambdaFit(1.0 - cosTheta, alpha));
}

/// The Charlie lobe's visibility, V = G / (4 NoL NoV), of its alpha.
float visCharlie(float NdotV, float NdotL, float alpha) {
    float a = max(alpha, 1e-6);
    float g = 1.0 + sheenLambda(NdotV, a) + sheenLambda(NdotL, a);
    return clamp(1.0 / (g * 4.0 * max(NdotV * NdotL, 1e-6)), 0.0, 1.0);
}

/// Schlick's Fresnel at cosine @p u from normal-incidence reflectance @p f0.
vec3 fresnelSchlick(float u, vec3 f0) {
    float x  = clamp(1.0 - u, 0.0, 1.0);
    float x2 = x * x;
    float f  = x2 * x2 * x;
    return f0 + (vec3(1.0) - f0) * f;
}

/// The way that a rough mirror of normal @p n mostly shows, of the GGX alpha @p a: it bends from the reflected way @p r toward the normal as the roughness grows (Lagarde and de Rousiers, 4.9.3), so that a rough floor at grazing does not reflect the bright horizon.
vec3 lobePeak(vec3 n, vec3 r, float a) {
    return normalize(mix(n, r, (1.0 - a) * (sqrt(1.0 - a) + a)));
}

/// Specular occlusion (Lagarde): AO weighted by view angle and roughness. Takes the GGX alpha.
float specularOcclusion(float NoV, float ao, float alpha) {
    return clamp(pow(NoV + ao, exp2(-16.0 * alpha - 1.0)) - 1.0 + ao, 0.0, 1.0);
}

/// Split-sum environment specular from the LUT's scale and bias @p dfg: the single-scatter energy @p FssEss, which a trace can replace, and the multi-scatter energy @p FmsEms that single scattering drops, lit by the irradiance (Fdez-Aguera).
void environmentEnergy(vec2 dfg, vec3 f0, out vec3 FssEss, out vec3 FmsEms) {
    FssEss = f0 * dfg.x + dfg.y;
    // Clamped: a bilinear tap at the LUT's edge can push dfg.x + dfg.y past one.
    float Ems  = clamp(1.0 - (dfg.x + dfg.y), 0.0, 1.0);
    vec3  Favg = f0 + (1.0 - f0) / 21.0;
    FmsEms = FssEss * Favg / max(1.0 - Ems * Favg, vec3(1e-4)) * Ems;
}

/// Normal-incidence reflectance: a dielectric's from its index of refraction, a metal's its albedo.
vec3 surfaceF0(float ior, vec3 albedo, float metallic) {
    float dielectric = pow((ior - 1.0) / (ior + 1.0), 2.0);
    return mix(vec3(dielectric), albedo, metallic);
}

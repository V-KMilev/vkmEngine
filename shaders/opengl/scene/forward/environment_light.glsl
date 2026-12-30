/** The environment's light on a forward fragment (sky, probes, irradiance volume) through its occlusions, under its clear coat and sheen, and what the reflection pass reads of it. Without a baked sky it falls back to flat ambient. */

#include "ambient.glsl"
#include "cluster_grid.glsl"
#include "scene_ao.glsl"
#include "lightmap.glsl"
#include "output.glsl"
#include "lobes.glsl"
#include "open_sky.glsl"
#include "flash.glsl"

layout(binding = IBL_SLOT_PREFILTER) uniform samplerCube u_prefilter;  ///< Roughness-prefiltered specular.

#ifdef DEEP_SNOW
const vec3 SNOW_BOUNCES = vec3(0.35);  ///< Snow that lies deep lights its own hollows as if it were no brighter: as bright as it is, it would show no shape under a closed sky.
#endif

/// The diffuse light @p irradiance gives @p s, @p kD its share once the specular has taken its own; the program's own.
vec3 environmentDiffuse(Surface s, vec3 irradiance, vec3 kD);

/// The environment's light on @p s. Writes the reflection inputs; @p specularPart is what of the result is reflected, @p FssEss the single-scatter energy a trace can replace.
vec3 environmentLight(Shading sh, Surface s, vec2 dfg, out vec3 specularPart, out vec3 FssEss) {
    vec3 N  = sh.N;
    vec3 Ng = sh.Ng;
    vec3 V  = sh.V;

    // Irradiance follows GTAO's bent normal, so that creases do not over-collect; the bend is from the geometric normal, so it carries over as an offset.
    vec2  screenUv = gl_FragCoord.xy / u_camera.viewport;
    float gtao     = aoAt(screenUv);
    vec3  bentN    = N;
    if (u_hasAO == 1) {
        vec3 bentWorld = normalize(mat3(u_camera.invView) * bentNormalAt(screenUv));
        bentN = normalize(N + (bentWorld - Ng));
    }
    // Both measure the same occlusion, so the stronger wins, not the product.
    float ao = min(s.ao, gtao);

    vec3 R = reflect(-V, N);

    // What the environment's specular takes, and the diffuse what is left (Fdez-Aguera, section 4).
    vec3 FmsEms;
    environmentEnergy(dfg, sh.f0, FssEss, FmsEms);
    vec3 kD = (1.0 - (FssEss + FmsEms)) * (1.0 - s.metallic);

    // Horizon occlusion drops reflections a normal map turns below the geometric surface.
    float horizon = min(1.0 + dot(R, Ng), 1.0);

    // The coat reflects off its smooth top (Rc).
    vec3 Rd = lobePeak(N, R, s.roughness * s.roughness);

    // The single-scatter part, dimmed by a coat's Fresnel and a sheen's share, plus the coat's mirror, each by its share of the one trace. Not occluded: a trace that hits has found the occluder itself.
    vec3  reflectWeight = FssEss;
    float underSheen    = hasSheen() ? 1.0 - sheenTaken(sh.NdotV) : 1.0;
    bool  hasCoat       = coated(s);
    float coatNoV       = max(dot(Ng, V), 1e-4);
    float coatFresnel   = hasCoat ? fresnelSchlick(coatNoV, vec3(COAT_F0)).x * s.clearcoat : 0.0;
    vec3  Rc            = reflect(-V, Ng);
    float traceLobe  = hasCoat ? min(s.roughness, s.clearcoatRoughness) : s.roughness;
    reflectWeight *= (1.0 - coatFresnel) * underSheen * traceShare(s.roughness, traceLobe);
    float coatWeight = coatFresnel * traceShare(s.clearcoatRoughness, traceLobe);
    ReflectWeight = vec4(reflectWeight + vec3(coatWeight), traceLobe);

    // Without a baked sky no reflection, and a flat floor for the diffuse; probes and the irradiance volume still replace both where they cover.
    float ccRough     = s.clearcoatRoughness;
    vec3  prefiltered = vec3(0.0);
    vec3  coat        = vec3(0.0);
    if (u_hasIBL == 1) {
        prefiltered = textureLod(u_prefilter, Rd, s.roughness * MAX_REFLECTION_LOD).rgb;
        coat        = hasCoat ? textureLod(u_prefilter, Rc, ccRough * MAX_REFLECTION_LOD).rgb : vec3(0);
    }

    // The cluster's probes walked once, for the diffuse light and the reflections, each probe's reflection blended over the sky's as its irradiance is.
    ProbeLight probes         = ProbeLight(vec3(0.0), 0.0, 0.0);
    vec3       prefilteredSum = vec3(0.0);
    vec3       coatSum        = vec3(0.0);
    for (uint bits = clusterProbes(sh.cluster); bits != 0u && probes.covered < 0.999; bits &= bits - 1u) {
        const int   p = findLSB(bits);
        const float w = probeShare(p, sh.P, probes.covered);
        if (w <= 0.0) continue;
        addProbeLight(probes, p, w, bentN);
        vec3  center  = u_probes.probes[p].center.xyz;
        vec3  extents = u_probes.probes[p].extents.xyz;
        float layer   = u_probes.probes[p].params.y;
        vec4  RpLayer = vec4(probeParallax(Rd, sh.P, center, extents), layer);
        prefilteredSum += textureLod(u_probePref, RpLayer, s.roughness * MAX_PROBE_LOD).rgb * w;
        if (hasCoat) {
            vec4 coatLayer = vec4(probeParallax(Rc, sh.P, center, extents), layer);
            coatSum += textureLod(u_probePref, coatLayer, ccRough * MAX_PROBE_LOD).rgb * w;
        }
    }
    const float sky = u_iblIntensity * (1.0 - probes.covered);
    prefiltered = prefilteredSum + prefiltered * sky;
    coat        = coatSum + coat * sky;

    // The volume read here, where it covers, rather than at a probe's center or infinity. It is read a pixel nearer to the eye: of a surface that goes on behind a wall, a pixel at the seam is shaded at its middle, which can lie behind the wall.
    const vec3    nearer      = sh.V * length(fwidth(sh.P));
    const Ambient environment = ambientFrom(probes, volumeLightAt(sh.P + nearer, Ng), bentN);
    vec3  irradiance    = environment.irradiance;
    float skySeen       = -1.0;  // As the lightmap has it; below 0 without one.
    float skyVisibility = 1.0;
#ifdef BAKED
    // The baked sky a fixed surface sees occludes as GTAO does, the stronger winning, GTAO adding what moves.
    if (sh.lightmapPage >= 0) {
        const float texelSky = lightmapSky(sh.lightmapUV, sh.lightmapPage);
        skySeen       = texelSky;
        skyVisibility = bakedSkyVisibility(texelSky, probes, environment.inVolume);
        ao            = min(ao, skyVisibility);
    }
#endif
    float specOcc = specularOcclusion(sh.NdotV, ao, s.roughness * s.roughness) * horizon * horizon;
    // The coat's top is never below its own horizon, so it takes no horizon term.
    float coatOcc = specularOcclusion(coatNoV, ao, s.clearcoatRoughness * s.clearcoatRoughness);

    // Reflection normalization (Lazarov): where the volume covers, a capture lit more than this point is dimmed by the irradiance ratio, never brightened (the sun is not in it).
    float normalization = environment.inVolume > 0.0 ? min(luma(irradiance) / max(luma(environment.captured), 1e-4), 1.0) : 1.0;
    prefiltered *= normalization;
    coat        *= normalization;

    if (u_weather.flash.w > 0.0) {
        // What stands in a room takes what its probe sees of the sky.
        const float open = skySeen >= 0.0 ? skySeen : max(surfaceOpenToSky(sh.P, Ng), probes.sky);
        irradiance  += open * flashOn(bentN);
        prefiltered += open * flashAlong(Rd, s.roughness);
        coat        += open * flashAlong(Rc, ccRough);
    }

    vec3 diffuseIBL  = environmentDiffuse(s, irradiance, kD);
    vec3 specularIBL = prefiltered * FssEss + FmsEms * irradiance;

    vec3 bounces = s.albedo;
#ifdef DEEP_SNOW
    if (vSnowDeep > -0.5) bounces = min(bounces, SNOW_BOUNCES);
#endif
    vec3 ambient = diffuseIBL * multiBounceOcclusion(ao, bounces) + specularIBL * specOcc;
    specularPart = specularIBL * specOcc;

    // A sheen takes its share before the base: its directional albedo of the irradiance, as a lobe as broad as cloth's gathers nearly what a diffuse one does.
    if (hasSheen()) {
        vec3 sheenIBL = u_material.sheenColor.rgb * sheenAlbedo(sh.NdotV) * irradiance * ao;
        ambient      = ambient * underSheen + sheenIBL;
        specularPart = specularPart * underSheen;
    }

    // The coat layer dims everything beneath by its Fresnel.
    if (hasCoat) {
        ambient      = ambient * (1.0 - coatFresnel) + coat * (coatFresnel * coatOcc);
        specularPart = specularPart * (1.0 - coatFresnel) + coat * (coatFresnel * coatOcc);
    }

    // Zero where nothing was read, so a trace there only adds. The alpha is how much of the sky's own reflection is left in it.
    ReflectEnv = vec4(
        reflectWeight * specOcc * prefiltered + coat * (coatWeight * coatOcc),
        normalization * skyVisibility * (1.0 - probes.covered)
    );
    return ambient;
}

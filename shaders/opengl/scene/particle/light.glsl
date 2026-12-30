/** The light reaching a particle, for the billboards' and strips' vertex stages: the environment from all round and its cluster's lights, each through pointShadow, with no surface to offset from. Needs camera.glsl, cluster_grid.glsl, shadows.glsl and ambient.glsl first. */

#include "open_sky.glsl"
#include "flash.glsl"

/// The light at a billboard, as a ball takes it: ambient from all round, plus the lights that agree on a way, and that way.
struct ParticleLight {
    vec3 ambient;
    vec3 color;
    vec3 direction;
};

/// The environment's mean radiance at @p p, with the light of @p probes there: its irradiance over PI averaged over the six axes, what an isotropic scatterer takes.
vec3 meanAmbient(uint probes, vec3 p) {
    const VolumeLight volume = volumeLightAt(p, vec3(0.0));
    vec3 sum = environmentIrradiance(probes, volume, p, vec3(1.0, 0.0, 0.0)) + environmentIrradiance(probes, volume, p, vec3(-1.0, 0.0, 0.0))
        + environmentIrradiance(probes, volume, p, vec3(0.0, 1.0, 0.0)) + environmentIrradiance(probes, volume, p, vec3(0.0, -1.0, 0.0))
        + environmentIrradiance(probes, volume, p, vec3(0.0, 0.0, 1.0)) + environmentIrradiance(probes, volume, p, vec3(0.0, 0.0, -1.0));
    sum /= 6.0;
    if (u_weather.flash.w > 0.0) sum += openToSky(p) * flashOn(vec3(0.0));
    return sum;
}

/// The light on a ball of radius @p size at @p p: the environment's mean, the cluster's lights summed, and the way that sum comes from, each light weighted by its luminance.
void gatherParticleLight(vec3 p, float size, out vec3 ambient, out vec3 sum, out vec3 toward) {
    sum    = vec3(0.0);
    toward = vec3(0.0);

    // Its cluster is where it is in the world, whichever projection draws it.
    float depth = max(viewDepthOf(p), u_camera.zNear);
    int   ci    = clusterIndex(screenUvOf(p), depth, u_camera.zNear, u_camera.zFar);
    ambient     = meanAmbient(clusterProbes(ci), p);
    for (int i = nextLight(ci, 0); i < u_lights.lightCount; i = nextLight(ci, i + 1)) {
        Light light    = u_lights.lights[i];
        vec3  lightCol = light.color.xyz * light.color.w;
        int   type     = int(light.position.w);

        vec3  L;
        float atten = punctualAttenuation(light, type, p, size, L);
        if (atten <= 0.0) continue;
        vec3 radiance = lightCol * atten * pointShadow(light, p) / PI;
        sum    += radiance;
        toward += L * luma(radiance);
    }
}

/// The light at @p p as a ball of radius @p size takes it; light that agrees on no way, as from two lamps either side, joins the ambient at the half a ball's wrap takes.
ParticleLight particleLightAt(vec3 p, float size) {
    vec3 sum;
    vec3 toward;
    ParticleLight lit;
    gatherParticleLight(p, size, lit.ambient, sum, toward);
    float pull    = length(toward);
    float total   = luma(sum);
    float aligned = total > 1e-6 ? min(pull / total, 1.0) : 0.0;
    lit.ambient  += sum * (1.0 - aligned) * 0.5;
    lit.color     = sum * aligned;
    lit.direction = pull > 1e-6 ? toward / pull : vec3(0.0, 1.0, 0.0);
    return lit;
}

/// As a card of half width @p size takes it, for a strip: all of it, from every way alike.
vec3 particleCardLightAt(vec3 p, float size) {
    vec3 ambient;
    vec3 sum;
    vec3 toward;
    gatherParticleLight(p, size, ambient, sum, toward);
    return ambient + sum;
}

/** IBL bake: the procedural atmosphere (Hillaire 2020) as linear sky radiance for the cube direction. Night adds only what lights the scene, the skyglow and the moon's halo; the sun's disc and the stars are the skybox's. */
in vec3 vLocalPos;

out vec4 FragColor;

layout(binding = BAKE_SLOT_TRANSMITTANCE)   uniform sampler2D u_transmittance;
layout(binding = BAKE_SLOT_MULTISCATTERING) uniform sampler2D u_multiScattering;

uniform vec3  u_sunDir;          ///< Unit, toward the sun.
uniform vec3  u_sunIlluminance;  ///< Above the air, before the air dims it.
uniform vec3  u_nightRadiance;   ///< The skyglow that lights the scene once the sun is down.
uniform vec3  u_moonDir;         ///< Unit, toward the moon.
uniform float u_moonHalo;        ///< The radiance of the glow around the moon.
uniform float u_throughRain;     ///< The share of the light low in the sky that comes through the rain.

#include "atmosphere.glsl"
#include "night_sky.glsl"
#include "cloudy_sky.glsl"

/// How much of its even light a closed cover sends down as a whole, and of the night's glow over it: as much as the banks do that stand over a scene as it begins.
const float COVER_LIGHTS = 1.4;
const float COVER_GLOWS  = 0.7;
const float COVER_GLARES = 2.0;  ///< How many times as bright as overhead it is at the most, toward a low sun or moon.

/// The sky without its clouds, by the light in the air.
vec3 airAlong(vec3 dir, vec3 sunDir) {
    const vec3 clear = u_sunIlluminance * skyRadiance(u_transmittance, u_multiScattering, dir, sunDir);
    return underCover(clear, dir.y > 0.0 ? 1.0 : ATMOSPHERE_GROUND_ALBEDO);
}

/// And what glows there by night.
vec3 glowAlong(vec3 dir, vec3 sunDir) {
    return glowUnderCover(skyNightGlow(dir, normalize(u_moonDir), u_nightRadiance, u_moonHalo, skyNightFactor(sunDir)));
}

void main() {
    const vec3 UP     = vec3(0.0, 1.0, 0.0);
    const vec3 dir    = normalize(vLocalPos);
    const vec3 sunDir = normalize(u_sunDir);
    const vec3 air    = airAlong(dir, sunDir);
    const vec3 glow   = glowAlong(dir, sunDir);

    vec3 color = air + glow;
    if (hasClouds()) {
        const vec3 airAbove  = airAlong(UP, sunDir);
        const vec3 glowAbove = glowAlong(UP, sunDir);
        float through;
        color = cloudsOver(color, dir, airAbove + glowAbove, through);

        // Its light is kept as it drifts, so it must not be that of the banks which stand overhead now. The glare round a low sun shows past the far ones alone, as in cloudsOver().
        const vec3  cover = COVER_LIGHTS * min(air, COVER_GLARES * airAbove) + COVER_GLOWS * min(glow, COVER_GLARES * glowAbove);
        const float past  = u_throughRain * (dir.y > 0.0 ? 1.0 - cloudsSeen(dir) : 1.0);
        color = mix(color, mix(cover, air + glow, past), u_closedSky.w);
    }
    FragColor = vec4(color, 1.0);
}

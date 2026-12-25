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

#include "atmosphere.glsl"
#include "night_sky.glsl"

void main() {
    vec3 dir    = normalize(vLocalPos);
    vec3 sunDir = normalize(u_sunDir);

    vec3 color = u_sunIlluminance * skyRadiance(u_transmittance, u_multiScattering, dir, sunDir);
    color += skyNightGlow(dir, normalize(u_moonDir), u_nightRadiance, u_moonHalo, skyNightFactor(sunDir));
    FragColor = vec4(color, 1.0);
}

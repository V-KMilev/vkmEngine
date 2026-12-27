/** The sky: the procedural one from the sky-view table with night's glow, or the environment cubemap, as linear radiance; the procedural sky adds its sun disc, stars and moon analytically. Only the froxel fog lies over it, at the far plane; with no sky it is black, still fogged. */

#include "fog.glsl"

in vec3 vDir;

out vec4 FragColor;

layout(binding = IBL_SLOT_ENV_CUBE) uniform samplerCube u_envCube;
layout(binding = SKY_SLOT_VIEW)     uniform sampler2D   u_skyViewLut;
uniform float u_iblIntensity;
uniform int   u_hasSky;   ///< 0: no sky; the background is black, then fogged.
uniform int   u_skyView;  ///< 1: the procedural sky, from u_skyViewLut; 0: the env cube.

uniform int   u_hasSun;            ///< 1: draw the analytic discs.
uniform vec3  u_sunDir;            ///< Toward the sun, normalized.
uniform float u_sunCosOuter;       ///< cos(angularRadius), the disc's edge.
uniform float u_sunCosInner;       ///< cos(GLSkyboxPass::DISC_CORE * angularRadius), the fully bright core.
uniform float u_sunDiscIntensity;  ///< The disc's radiance.
uniform vec3  u_sunColor;          ///< The disc's tint, the sunlight through the atmosphere.

uniform vec3  u_moonDir;        ///< Toward the moon, normalized.
uniform float u_moonIntensity;
uniform float u_moonHalo;       ///< The radiance of the glow around the moon.
uniform vec3  u_nightRadiance;  ///< The skyglow floor.

uniform vec3  u_bowLight;  ///< The sunlight on the drops in the air, which send a rainbow back; 0 for none.

#include "atmosphere.glsl"
#include "night_sky.glsl"
#include "cloudy_sky.glsl"
#include "tiling_noise.glsl"
#include "bolt.glsl"

const float BOW_BRIGHT = 0.055;  ///< The radiance of a rainbow, per unit of the light on its drops.

/// The sky-view table along @p dir, its azimuth measured from the sun's; overhead the sun has none, and any azimuth reads the same.
vec3 skyView(vec3 dir) {
    vec2  across     = dir.xz;
    vec2  sunAcross  = u_sunDir.xz;
    float lengths    = length(across) * length(sunAcross);
    float azimuthCos = lengths > 1e-6 ? dot(across, sunAcross) / lengths : 1.0;
    vec2  unit       = skyViewUnit(dir.y, azimuthCos);
    return textureLod(u_skyViewLut, lutUv(unit, SKY_VIEW_LUT_SIZE), 0.0).rgb;
}

/// The procedural sky without its clouds.
vec3 skyAlong(vec3 dir, float night) {
    return skyView(dir) + glowUnderCover(skyNightGlow(dir, u_moonDir, u_nightRadiance, u_moonHalo, night));
}

/// The light of a rainbow along @p dir, by how far that is from the point opposite the sun: a bow that is red outside, a wider and fainter one round it that is red inside, and a brighter sky within the first.
vec3 rainbowAlong(vec3 dir) {
    if (u_bowLight == vec3(0.0)) return vec3(0.0);
    const float away   = degrees(acos(clamp(-dot(dir, u_sunDir), -1.0, 1.0)));
    const vec3  first  = (away - vec3(42.1, 41.4, 40.7)) / 0.5;
    const vec3  second = (away - vec3(50.8, 51.9, 53.0)) / 0.85;
    const float within = 0.2 * smoothstep(20.0, 40.0, away) * (1.0 - smoothstep(40.7, 42.1, away));
    return BOW_BRIGHT * u_bowLight * (exp(-0.5 * first * first) + 0.28 * exp(-0.5 * second * second) + within);
}

void main() {
    vec3  dir   = normalize(vDir);
    vec3  color = vec3(0.0);
    float night = skyNightFactor(u_sunDir);
    float through = 1.0;  // What the clouds let through of the lights behind them.
    if (u_hasSky == 1) {
        if (u_skyView == 1) {
            color = skyAlong(dir, night);
            if (hasClouds()) color = cloudsOver(color, dir, skyAlong(vec3(0.0, 1.0, 0.0), night), through);
            color += rainbowAlong(dir);
        } else {
            color = texture(u_envCube, dir).rgb;
        }
        color *= u_iblIntensity;
    }

    if (u_hasSky == 1 && u_hasSun == 1) {
        // Fades with the daylight, or it would burn through the night sky from below the horizon.
        float sun = skyDisc(dir, u_sunDir, u_sunCosOuter, u_sunCosInner);
        color += through * sun * (1.0 - night) * u_sunDiscIntensity * u_sunColor;

        if (night > 0.0) {
            // Not clipped at the horizon: that would draw attention to an edge the atmosphere already softens.
            float stars = skyStarField(dir, STAR_DENSITY);
            color += through * stars * skyStarFactor(u_sunDir) * STAR_INTENSITY * vec3(0.92, 0.95, 1.0);

            float moon = skyDisc(dir, u_moonDir, MOON_COS_OUTER, MOON_COS_INNER);
            color += through * moon * night * u_moonIntensity * vec3(0.95, 0.95, 0.88);
        }
    }

    vec4 fog = localFogAt(
        gl_FragCoord.xy / u_camera.viewport,
        linearizeViewDepth(gl_FragCoord.z, u_camera.invProjection)
    );
    FragColor = vec4(color * fog.a + fog.rgb, 1.0);
    // It takes the air up to itself alone.
    if (u_weather.strike.z > 0.0) FragColor.rgb += boltAlong(dir);
}

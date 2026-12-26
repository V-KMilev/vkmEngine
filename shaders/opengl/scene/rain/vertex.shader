/** The rain round the eye without attributes: each instance a streak as long as a blink of a film camera sees a drop fall. A drop's place follows from its number and the time alone, wrapped in a box round the eye, so it stands in the world as the eye moves. A splash is a few droplets that jump off what the rain lands on. */

#include "camera.glsl"
#include "constants.glsl"
#include "cluster_grid.glsl"
#include "shadows.glsl"
#include "ambient.glsl"
#include "open_sky.glsl"
#include "flash.glsl"
#include "tiling_noise.glsl"

uniform int   u_splashes;  ///< 1 for the droplets off the ground, 0 for the drops in the air.
uniform float u_box;       ///< The box's edge, in meters.
uniform vec3  u_center;    ///< Its middle.
uniform vec3  u_shift;     ///< How far the drops have come, less where the middle is, in boxes.
uniform vec3  u_velocity;  ///< Of the drops, in m/s.
uniform float u_width;     ///< Of a drop, in meters.
uniform float u_strength;  ///< The opacity of one that is at least a pixel wide.
uniform float u_clock;     ///< In lives of a splash.

out vec2       vAt;  ///< x across the streak, y along it: -1 to 1.
flat out vec3  vColor;
flat out float vAlpha;

/// How long the film is open for one picture, in seconds.
const float BLINK = 1.0 / 50.0;

struct Streak {
    vec3  head;
    vec3  along;  ///< From the head back to where it was a blink ago.
    float shown;  ///< 0 for one that is not drawn.
};

const Streak NONE = Streak(vec3(0.0), vec3(0.0), 0.0);

/// The light that a drop at @p p shows the eye: what stands round it, turned upside down, and the lamps that shine through it.
vec3 dropLight(vec3 p) {
    const vec3  onward = -toViewer(p);
    const float depth  = max(viewDepthOf(p), u_camera.zNear);
    const int   ci     = clusterIndex(screenUvOf(p), depth, u_camera.zNear, u_camera.zFar);
    vec3 light = environmentIrradiance(clusterProbes(ci), volumeLightAt(p, vec3(0.0)), p, normalize(vec3(onward.x, 0.6, onward.z)));
    if (u_weather.flash.w > 0.0) light += flashAlong(onward, 1.0);
    for (int i = nextLight(ci, 0); i < u_lights.lightCount; i = nextLight(ci, i + 1)) {
        const Light lamp = u_lights.lights[i];
        vec3  L;
        const float atten = punctualAttenuation(lamp, int(lamp.position.w), p, 0.05, L);
        if (atten <= 0.0) continue;
        const float ahead = max(dot(onward, L), 0.0);
        const float phase = 0.25 + 3.0 * ahead * ahead * ahead * ahead * ahead * ahead;
        light += lamp.color.xyz * (lamp.color.w * atten * pointShadow(lamp, p) * phase / PI);
    }
    return light;
}

/// Drop @p n in the air, none under a roof.
Streak fallingDrop(int n) {
    const vec3 head = u_center + u_box * (fract(noiseHash3(ivec3(n, 7, 11)) + u_shift) - 0.5);
    if (openSkyKnows(head) > 0.0 && head.y < topAt(head)) return NONE;
    const vec3 off = abs(head - u_center) / (0.5 * u_box);
    return Streak(head, -u_velocity * BLINK, 1.0 - smoothstep(0.7, 1.0, max(off.x, max(off.y, off.z))));
}

/// Droplet @p n off the ground: a few leap from where one drop has landed, and with each life of a splash it moves elsewhere.
Streak leapingDroplet(int n) {
    const int   splash = n / RAIN_DROPLETS;
    const float lives  = u_clock + noiseHash(ivec3(splash, 3, 5));
    const int   life   = int(floor(lives));
    const float age    = fract(lives);
    const vec2  where  = fract(noiseHash3(ivec3(splash, life, 17)).xy + u_shift.xz) - 0.5;
    vec3 head = u_center + u_box * vec3(where.x, 0.0, where.y);
    if (openSkyKnows(head) <= 0.0) return NONE;
    head.y = topAt(head);

    const vec3  chance  = noiseHash3(ivec3(n, life, 23));
    const float turn    = 2.0 * PI * chance.x;
    const float outward = 0.2 + 0.6 * chance.y;
    const vec3  leap    = vec3(cos(turn) * outward, 0.5 + chance.z, sin(turn) * outward);
    const float t       = age * RAIN_SPLASH_LIFE;
    const vec3  fallen  = vec3(0.0, 0.5 * GRAVITY * t * t, 0.0);
    const vec3  speed   = leap - vec3(0.0, GRAVITY * t, 0.0);
    const float rim     = 2.0 * max(abs(where.x), abs(where.y));
    // Shorter than its blink, as a droplet so small slows in the air.
    return Streak(head + leap * (t + 0.01) - fallen, -0.35 * BLINK * speed, (1.0 - smoothstep(0.6, 1.0, rim)) * (1.0 - age * age));
}

/// Whether a streak at @p middle, @p reach long, may lie in the picture.
bool inPicture(vec3 middle, float reach) {
    const vec4  clip = u_camera.viewProjection * vec4(middle, 1.0);
    const float rim  = clip.w + reach * max(u_camera.projection[0][0], u_camera.projection[1][1]);
    return all(lessThanEqual(abs(clip.xy), vec2(rim)));
}

void main() {
    const Streak streak = u_splashes == 0 ? fallingDrop(gl_InstanceID) : leapingDroplet(gl_InstanceID);
    const vec3   middle = streak.head + 0.5 * streak.along;
    const float  depth  = viewDepthOf(middle);
    // One right before the eye would cross the whole picture.
    const float  shown  = streak.shown * smoothstep(0.25, 0.9, depth);

    vAt         = vec2(0.0);
    vColor      = vec3(0.0);
    vAlpha      = 0.0;
    gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
    if (shown <= 0.0 || !inPicture(middle, length(streak.along))) return;

    // Never thinner than a pixel, or it breaks into dots; a far one fades instead.
    const float pixel  = 2.0 * depth / (u_camera.projection[1][1] * u_camera.viewport.y);
    const float width  = max(u_width, 1.4 * pixel);
    const vec3  onward = normalize(streak.along);
    const vec3  across = cross(toViewer(middle), onward);
    const vec3  beside = across / max(length(across), 1e-6);

    vAt    = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2.0 - 1.0;
    vColor = dropLight(middle);
    vAlpha = u_strength * shown * min(u_width / width, 1.0);
    const vec3 corner = middle + 0.5 * (width * (beside * vAt.x + onward * vAt.y) + streak.along * vAt.y);
    gl_Position = u_camera.viewProjection * vec4(corner, 1.0);
}

/** A part of a dome of clouds (cloudy_sky.glsl): each texel marches its ray through the layer of clouds and gathers how the sun and the sky light what it meets. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = 0, rgb10_a2) uniform writeonly image2DArray u_dome;

layout(binding = CLOUD_SLOT_BODY) uniform sampler3D u_body;
layout(binding = CLOUD_SLOT_EDGE) uniform sampler3D u_edge;

uniform ivec2 u_corner;     ///< The part's first texel.
uniform int   u_layer;      ///< The dome drawn.
uniform vec4  u_drift;      ///< Of the clouds' pattern over the eye (cloudOver).
uniform vec2  u_bodyDrift;  ///< Of the clouds' body over the eye, in its tiles.
uniform float u_cover;
uniform float u_closed;     ///< How far the clouds have grown into one layer.
uniform vec3  u_toLight;    ///< Unit, toward the sun or the moon.

#include "atmosphere.glsl"
#include "clouds.glsl"
#include "cloud_dome.glsl"

const int   STEPS       = 160;      ///< The most of a ray.
const float OPAQUE      = 0.01;     ///< A ray ends where the clouds before it let less through.
const float FARTHEST    = 14000.0;  ///< The most of the layer that a ray crosses, in meters.
const float NEAR_STEP   = 15.0;     ///< The shortest step in a cloud, in meters.
const float FAR_STEP    = 0.004;    ///< A step in a far cloud, as a share of its distance: a few of the dome's texels.
const float CLEAR_STEP  = 4.0;      ///< A step in clear air, in steps in a cloud.
const int   LIGHT_STEPS = 5;
const float LIGHT_FIRST = 50.0;     ///< The first step toward the light, in meters.
const float LIGHT_GROWS = 1.9;
const float EXTINCTION  = 0.05;     ///< Per meter, where the cloud is thickest.
const float BANKS       = 1.6;      ///< How strongly the banks of a closed cover stand out,
const float HEAPS       = 0.9;      ///< and the heaps along them.
const float FOOT_RISES  = 0.25;     ///< How far up its foot lies where it hangs least, as a share of the layer.
const float DARKENS     = 2.4;      ///< How much darker it is where it hangs lowest than where least, in stops.

/// The height of @p p over the ground, as a share of the layer.
float heightIn(vec3 p) {
    float over = p.y + dot(p.xz, p.xz) / (2.0 * ATMOSPHERE_PLANET_RADIUS);
    return (over - CLOUD_FOOT) / (CLOUD_TOP - CLOUD_FOOT);
}

/// How low a closed cover hangs over @p point, 0 to 1: long banks with heaps along them.
float hangs(vec2 point) {
    const float bank  = cloudPattern(point, u_drift);
    const vec2  heaps = point / CLOUD_BODY_TILE - u_bodyDrift;
    const float heap  = 0.6 * textureLod(u_body, vec3(heaps.x, 0.3, heaps.y), 0.0).r + 0.4 * textureLod(u_body, vec3(2.0 * heaps, 0.6).xzy, 0.0).r;
    return smoothstep(0.0, 1.0, 0.5 + BANKS * (bank - 0.5) + HEAPS * (heap - 0.35));
}

/// How thick the cloud is at @p p, whose height in the layer is @p h: 0 to 1. A closed cover hangs down as far as @p low says (hangs). Only a @p frayed one has its fine edge.
float density(vec3 p, float h, float low, bool frayed) {
    float over = cloudOver(p.xz, u_drift, u_cover);
    if (over <= 0.0) return 0.0;
    float foot    = u_closed * FOOT_RISES * (1.0 - low) * over;  // Less where the cloud is thin, or it would open there.
    float profile = smoothstep(foot, foot + 0.08, h) * underTop(over, h);
    vec3  at      = vec3(p.xz / CLOUD_BODY_TILE - u_bodyDrift, h).xzy;
    float d       = cloudThickness(over, textureLod(u_body, at, 0.0).r, profile, u_closed);
    if (frayed && d > 0.0) {
        // Whole tiles of the edge lie in one of the body, so both drift alike.
        vec3  fine = vec3(at.x, h * (CLOUD_TOP - CLOUD_FOOT) / CLOUD_BODY_TILE, at.z) * CLOUD_EDGE_TILES;
        float worn = textureLod(u_edge, fine, 0.0).r;
        d = remapUp(d, 0.32 * (1.0 - worn) * (1.0 - 0.5 * h));
    }
    return d;
}

/// How much cloud lies between @p p, where it hangs @p low, and the light, as an optical depth.
float depthToLight(vec3 p, float low) {
    float depth = 0.0;
    float at    = 0.0;
    float dt    = LIGHT_FIRST;
    for (int i = 0; i < LIGHT_STEPS; ++i) {
        vec3  q = p + u_toLight * (at + 0.5 * dt);
        float h = heightIn(q);
        if (h < 1.0) depth += density(q, h, low, i < 2) * EXTINCTION * dt;
        at += dt;
        dt *= LIGHT_GROWS;
    }
    return depth;
}

float phaseHG(float mu, float g) {
    return (1.0 - g * g) / (4.0 * PI * pow(1.0 + g * g - 2.0 * g * mu, 1.5));
}

/// The sunlight scattered toward the eye behind an optical depth of @p depth. Each further order goes deeper and more evenly round (Wrenninge 2013).
float scattered(float depth, float mu) {
    float sum = 0.0;
    float a = 1.0, b = 1.0, g = 1.0;
    for (int order = 0; order < 4; ++order) {
        sum += a * exp(-depth * b) * mix(phaseHG(mu, 0.8 * g), phaseHG(mu, -0.2 * g), 0.35);
        a *= 0.62;
        b *= 0.35;
        g *= 0.5;
    }
    return 3.0 * sum;
}

void main() {
    ivec2 texel = u_corner + ivec2(gl_GlobalInvocationID.xy);
    ivec2 size  = imageSize(u_dome).xy;
    vec3  dir   = domeDir((vec2(texel) + 0.5) / vec2(size));
    float from  = distanceToHeight(dir, CLOUD_FOOT);
    float to    = min(distanceToHeight(dir, CLOUD_TOP), from + FARTHEST);
    float mu    = dot(dir, u_toLight);

    // Each ray begins at another part of a step, so that the steps show as fine grain and not as bands (interleaved gradient noise, Jimenez 2014).
    float begin = fract(52.9829189 * fract(dot(vec2(texel), vec2(0.06711056, 0.00583715))));

    // What comes down through a closed layer.
    float glow    = u_closed * CLOUD_GLOW * max(u_toLight.y, 0.0);

    float sun     = 0.0;
    float sky     = 0.0;
    float through = 1.0;
    float t       = from;
    int   clear   = 1;  // The steps since the ray was last in a cloud.
    for (int i = 0; i < STEPS && t < to && through > OPAQUE; ++i) {
        float dt = max(NEAR_STEP, FAR_STEP * t);
        vec3  p  = dir * (t + begin * dt);
        float h  = heightIn(p);
        float low = u_closed > 0.0 ? hangs(p.xz) : 0.0;
        float d   = density(p, h, low, true);
        if (d <= 0.0) {
            ++clear;
            t += clear > 4 ? CLEAR_STEP * dt : dt;
            continue;
        }
        // A long step met a cloud somewhere behind this point, so the ray goes back and walks into it.
        if (clear > 4) {
            clear = 1;
            t    -= (CLEAR_STEP - 1.0) * dt;
            continue;
        }
        clear = 0;
        float kept  = exp(-d * EXTINCTION * dt);
        float share = through * (1.0 - kept);
        // The lower it hangs the more of it lies over this point, and the darker it is. About as bright as an even cover on the whole.
        float dim   = mix(1.0, exp2(DARKENS * (0.35 - low)), u_closed);
        sun     += share * (scattered(depthToLight(p, low), mu) + glow * dim);
        sky     += share * 0.9 * mix(0.35, 1.0, h) * dim;
        through *= kept;
        t       += dt;
    }
    // What a ray that was ended early still let through would show a bright star.
    through = max(through - OPAQUE, 0.0) / (1.0 - OPAQUE);
    imageStore(u_dome, ivec3(texel, u_layer), vec4(sqrt(sun / CLOUD_SUN_MOST), sqrt(sky), through, 1.0));
}

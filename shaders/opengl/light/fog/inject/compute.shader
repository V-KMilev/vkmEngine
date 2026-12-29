/** Froxel fog, light injection: per froxel, how thick the weather's air is (a) and the light that its clusters' lights and the environment scatter there (rgb), and behind all of these the same of the fog alone that lies under a roof too (GLFogVolume). Every shadowed light casts through its shadow, so that light shafts fall out of the integration. */

#include "constants.glsl"
#include "depth.glsl"
#include "cluster_grid.glsl"
#include "shadows.glsl"  // pointShadow
#include "camera.glsl"
#include "ambient.glsl"  // environmentIrradiance
#include "open_sky.glsl"
#include "flash.glsl"
#include "wind.glsl"
#include "weather_air.glsl"

layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE, local_size_z = 1) in;

layout(binding = 0, rgba16f) uniform writeonly image3D u_scatter;

/// How far fog, rain and snow scatter forward.
const float FORWARD_G = 0.75;

/// Of the light that the sky sends into the air, how much stays that of the sky above however deep in it: white water and ice take none.
const float FROM_ABOVE = 0.8;

/// Henyey-Greenstein phase for scattering angle cosine @p cosT, asymmetry @p g.
float phaseHG(float cosT, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(1.0 + g2 - 2.0 * g * cosT, 1.5));
}

/// A back-scattering lobe beside the forward one, so that sunlit fog keeps its light with the sun behind the eye.
const float BACK_G     = -0.3;
const float BACK_SHARE = 0.2;

/// The share of the light, per steradian, that turns by the angle of cosine @p cosT.
float phase(float cosT) {
    return mix(phaseHG(cosT, FORWARD_G), phaseHG(cosT, BACK_G), BACK_SHARE);
}

/// The widest angle, seen from the lamp, that a step of lampScatter covers.
const float LAMP_STEP = 0.0625 * PI;

/// The places along a froxel that the sun's shadow is read at, as a shaft of light may be thinner than a froxel is deep.
const int SUN_READS = 4;

/// The mean of what a lamp scatters along @p V, toward the viewer, from a froxel: from the part of its ray that lies @p from to @p to meters past its @p center and, for a spot, in its cone. @p radius is that of a disc as large as the froxel's cross-section. Each step covers the same angle seen from the lamp (Kulla and Fajardo 2012), over which the inverse square cancels out, so the glow does not flash as the froxels pass the lamp. @p middle is where the middle of the whole angle meets the ray: the froxel's shadow is read there.
float lampScatter(Light light, int type, vec3 center, vec3 V, float from, float to, float radius, out vec3 middle) {
    vec3  toLight = light.position.xyz - center;
    float nearest = -dot(toLight, V);
    vec3  aside   = toLight + V * nearest;
    vec3  side    = aside / max(length(aside), 1e-4);
    // A lamp at the disc's middle lights it on average as it does at half the radius.
    float off     = max(length(aside), 0.5 * radius);
    // A lamp reaches a froxel's width at least, its light thinner by as much. With a shorter reach it would light no froxel where it stands between four rays.
    float reach   = max(light.direction.w, 2.0 * radius);
    float first   = atan((from - nearest) / off);
    float last    = atan((to - nearest) / off);
    float widest  = LAMP_STEP;
    middle        = center;
    if (type == LIGHT_SPOT) {
        // At an angle along the ray, the cosine off the cone's axis is length(axis) * cos(angle - lean). So the cone holds one stretch of the ray, and a step covers a quarter of the cone at most.
        vec2  axis = -vec2(dot(light.direction.xyz, side), dot(light.direction.xyz, V));
        float wide = acos(clamp(-light.spot.y / (light.spot.x * max(length(axis), 1e-6)), -1.0, 1.0));
        if (wide <= 0.0) return 0.0;
        float lean = atan(axis.y, axis.x);
        first  = max(first, lean - wide);
        last   = min(last, lean + wide);
        widest = min(widest, 0.5 * wide);
    }
    if (last <= first) return 0.0;
    float turn  = last - first;
    int   steps = int(ceil(turn / widest));
    middle      = center - V * clamp(nearest + off * tan(first + 0.5 * turn), from, to);

    float sum = 0.0;
    for (int i = 0; i < steps; ++i) {
        float angle = first + turn * (float(i) + 0.5) / float(steps);
        float atten = distanceWindow(off / cos(angle), reach);
        if (type == LIGHT_SPOT) atten *= spotAttenuation(light, side * cos(angle) + V * sin(angle));
        sum += atten * phase(-sin(angle));
    }
    return sum * turn * light.direction.w / (reach * float(steps) * off * (to - from));
}

void main() {
    ivec3 dims   = imageSize(u_scatter);
    ivec3 froxel = ivec3(gl_GlobalInvocationID);
    if (froxel.x >= dims.x || froxel.y >= dims.y || froxel.z >= FOG_SLICES) return;
    const ivec3 indoors = froxel + ivec3(0, 0, FOG_SLICES);

    vec2  uv    = (vec2(froxel.xy) + 0.5) / vec2(float(dims.x), float(dims.y));
    float depth = fogSliceToViewDepth(float(froxel.z) + 0.5);
    vec3  viewP  = viewPointOnRay(nearPlaneAt(uv), depth);
    vec3  worldP = (u_camera.invView * vec4(viewP, 1.0)).xyz;

    vec3 V = toViewer(worldP);

    // The ends of the froxel's part of its ray, from its center, and the radius of a disc as large as its cross-section square to the ray.
    float nearEnd  = fogSliceToViewDepth(float(froxel.z));
    float farEnd   = fogSliceToViewDepth(float(froxel.z) + 1.0);
    float perDepth = rayPerViewDepth(uv);
    float from     = perDepth * (nearEnd - depth);
    float to       = perDepth * (farEnd - depth);
    vec2  size     = abs(viewPointOnRay(nearPlaneAt(uv + 1.0 / vec2(dims.xy)), depth).xy - viewP.xy);
    float radius   = sqrt(size.x * size.y / (PI * perDepth));

    const Air   air   = airBetween(worldP - V * from, worldP - V * to, 2.0 * radius);
    const float thick = air.white + air.fog;
    if (thick <= 0.0) {
        imageStore(u_scatter, froxel, vec4(0.0));
        imageStore(u_scatter, indoors, vec4(0.0));
        return;
    }

    // The clusters under its ends, as the two grids need not align.
    ivec2 ci = ivec2(
        clusterIndex(uv, nearEnd, u_camera.zNear, u_camera.zFar),
        clusterIndex(uv, farEnd, u_camera.zNear, u_camera.zFar)
    );

    vec3 inScatter = vec3(0.0);
    for (int i = nextLight(ci, 0); i < u_lights.lightCount; i = nextLight(ci, i + 1)) {
        Light light = u_lights.lights[i];

        int   type = int(light.position.w);
        bool  sun  = type == LIGHT_DIRECTIONAL;
        vec3  at;
        float lit  = light.color.w * (sun
            ? phase(dot(V, light.direction.xyz))
            : lampScatter(light, type, worldP, V, from, to, radius, at));
        if (lit <= 0.0 || (sun && coverClosed())) continue;
        int   reads = sun ? SUN_READS : 1;
        float open  = 0.0;
        for (int k = 0; k < reads; ++k) {
            if (sun) at = worldP - V * mix(from, to, (float(k) + 0.5) / float(SUN_READS));
            open += pointShadow(light, at);
        }
        inScatter += light.color.xyz * (lit * open / float(reads));
    }

    // The environment, its sky and volume alone.
    const VolumeLight volume = volumeLightAt(worldP, vec3(0.0));
    const vec3 up   = environmentIrradiance(NO_PROBES, volume, worldP, vec3(0.0, 1.0, 0.0));
    const vec3 down = environmentIrradiance(NO_PROBES, volume, worldP, vec3(0.0, -1.0, 0.0));
    inScatter += mix(down, up, FROM_ABOVE);
    if (u_weather.flash.w > 0.0) inScatter += openToSky(worldP) * flashOn(vec3(0.0));

    // Held to a half float's range: one infinite froxel would poison the column behind it.
    const vec3 most = vec3(HALF_MAX);
    imageStore(u_scatter, froxel, vec4(min(inScatter * (air.white + air.fog * u_weather.tint.rgb), most), thick));
    imageStore(u_scatter, indoors, vec4(min(inScatter * air.indoors * u_weather.tint.rgb, most), air.indoors));
}

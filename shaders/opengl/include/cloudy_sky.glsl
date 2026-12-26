/** The clouds laid over a sky, from the domes of GLClouds. It needs atmosphere.glsl first. */

#include "bspline.glsl"
#include "cloud_dome.glsl"

layout(binding = CLOUD_SLOT_DOMES) uniform sampler2DArray u_cloudDomes;

uniform vec4  u_cloudFrom;    ///< The dome that fades out: xy how far the clouds have moved over the eye since it was drawn, in meters along X and Z; z its layer, below 0 for a sky without clouds; w its share.
uniform vec4  u_cloudTo;      ///< The dome that fades in, likewise.
uniform vec3  u_cloudLight;   ///< The sunlight or the moonlight on the clouds.

bool hasClouds() {
    return max(u_cloudFrom.z, u_cloudTo.z) >= 0.0;
}

/// What a dome adds along @p dir, by its share: x the share of the sunlight that comes this way, y of the light from above, z what shines through.
vec3 domeAlong(vec3 dir, vec4 dome) {
    if (dome.z < 0.0) return vec3(0.0, 0.0, dome.w);
    vec3 at = dir * distanceToHeight(dir, CLOUD_MIDDLE);
    at.xz  -= dome.xy;
    vec2 at0, at1, g0, g1;
    bsplineReads(domeUv(normalize(at)), vec2(textureSize(u_cloudDomes, 0).xy), at0, at1, g0, g1);
    vec4 near0 = textureLod(u_cloudDomes, vec3(at0.x, at0.y, dome.z), 0.0);
    vec4 near1 = textureLod(u_cloudDomes, vec3(at1.x, at0.y, dome.z), 0.0);
    vec4 far0  = textureLod(u_cloudDomes, vec3(at0.x, at1.y, dome.z), 0.0);
    vec4 far1  = textureLod(u_cloudDomes, vec3(at1.x, at1.y, dome.z), 0.0);
    vec3 stored = bsplineCombine(g0, g1, near0, near1, far0, far1).xyz;
    return dome.w * vec3(stored.x * stored.x * CLOUD_SUN_MOST, stored.y * stored.y, stored.z);
}

/// The clouds over @p sky, the sky's light along @p dir, with @p above the light from straight above. @p through is what they let through of a light behind them.
vec3 cloudsOver(vec3 sky, vec3 dir, vec3 above, out float through) {
    // A closed cover hides every light, also where it is thin and where the sky goes on below its foot.
    through = 1.0 - u_closedSky.w;
    if (dir.y <= 0.0) return sky;
    vec3 clouds = domeAlong(dir, u_cloudFrom) + domeAlong(dir, u_cloudTo);

    // The air before a far cloud takes it into the sky's own color. A light behind the cloud stays hidden.
    float near = exp(-distanceToHeight(dir, CLOUD_MIDDLE) / CLOUD_AIR);
    vec3  lit  = u_cloudLight * clouds.x + above * clouds.y;
    through = mix(1.0, clouds.z, near);
    return mix(sky, sky * clouds.z + lit, near);
}

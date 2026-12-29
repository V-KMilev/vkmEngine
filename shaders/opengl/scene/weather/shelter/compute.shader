/** Where a roof, a wall or a hill keeps off what falls: for each place round the eye the height under which none of it can be. The map lies along the wind, a line of texels each way that the wind takes, so the highest that any place upwind shadows is the running maximum of a line. One layer for the rain and one for the snow; r is the stream that the wind drives, g the one in the eddies (GLWeatherPass). */

#include "camera.glsl"
#include "shadows.glsl"
#include "open_sky.glsl"

layout(local_size_x = 64) in;

layout(binding = 0, rg16f) uniform writeonly image2DArray u_shelter;  ///< In meters over the eye.

uniform vec2 u_middle;  ///< Of the map, along X and Z.
uniform vec2 u_toward;  ///< The way the wind blows, of length 1.
uniform vec2 u_sinks;   ///< How far each stream falls on a meter of its way, in meters.
uniform int  u_layer;

/// A group works out one line of the map, and each of its invocations a run of the line. The line begins this far upwind of the map, in texels, for what stands out there.
const int UPWIND = 384;
const int RUN    = (SHELTER_RES + UPWIND) / int(gl_WorkGroupSize.x);

/// The highest of each run.
shared vec2 s_highest[gl_WorkGroupSize.x];

/// The highest that the shadow of what stands at texel @p at reaches, were it cast back to the start of its line.
vec2 castAt(ivec2 at) {
    const vec2 out2   = SHELTER_TEXEL * (vec2(at) + 0.5 - 0.5 * float(SHELTER_RES));
    const vec2 aside  = vec2(-u_toward.y, u_toward.x);
    const vec2 place  = u_middle + out2.x * u_toward + out2.y * aside;
    const vec2 uv     = onOpenSky(vec3(place.x, 0.0, place.y)).xy;
    // The nearest four, so no line slips between the texels of a thin wall.
    const vec4 depths = textureGather(u_openSky, uv);
    const float top   = heightOf(min(min(depths.x, depths.y), min(depths.z, depths.w)));
    return top + SHELTER_TEXEL * float(at.x) * u_sinks;
}

void main() {
    const int   run   = int(gl_LocalInvocationID.x);
    const ivec2 first = ivec2(run * RUN - UPWIND, gl_WorkGroupID.y);
    vec2 upTo[RUN];
    vec2 highest = vec2(NO_HEIGHT);
    for (int i = 0; i < RUN; ++i) {
        highest = max(highest, castAt(first + ivec2(i, 0)));
        upTo[i] = highest;
    }
    s_highest[run] = highest;
    barrier();
    vec2 before = vec2(NO_HEIGHT);
    for (int i = 0; i < run; ++i) before = max(before, s_highest[i]);
    for (int i = max(-first.x, 0); i < RUN; ++i) {
        const ivec2 at   = first + ivec2(i, 0);
        const vec2 under = max(before, upTo[i]) - SHELTER_TEXEL * float(at.x) * u_sinks - u_camera.cameraPosition.y;
        imageStore(u_shelter, ivec3(at, u_layer), vec4(under, 0.0, 0.0));
    }
}

/**
 * Where windBends puts points of plants, and the wind there, to compare with Wind::roomToSway and Wind::at.
 */
layout(local_size_x = 64) in;

#include "../../../../../shaders/opengl/include/wind.glsl"

layout(std430, binding = 0) buffer Points {
    vec4 at[];  // in: xyz = a point of a plant that stands on the ground under the origin, w = its sway; out: xyz = where the wind puts it, w = the wind's speed over it
} u_points;

void main() {
    const uint i    = gl_GlobalInvocationID.x;
    const vec4 read = u_points.at[i];
    u_points.at[i] = vec4(windBends(read.xyz, vec3(0.0), read.w), u_weather.wind.z * gustAt(read.xz));
}

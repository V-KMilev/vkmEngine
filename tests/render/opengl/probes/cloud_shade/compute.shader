/**
 * The share of the sunlight that the clouds let through to points of the ground, by their shade there and by the dome that the sky shows, to compare with each other and with Clouds::sunlight.
 */
layout(local_size_x = 64) in;

#include "../../../../../shaders/opengl/include/atmosphere.glsl"
#include "../../../../../shaders/opengl/include/clouds.glsl"
#include "../../../../../shaders/opengl/include/cloudy_sky.glsl"

uniform vec3 u_toSun;
uniform vec3 u_eye;  // Where the sky is seen from.

layout(std430, binding = 0) buffer Points {
    vec4 at[];  // in: xyz = a point; out: x = the share by the shade, y = by the sky, where it shows the cloud between the point and the sun
} u_points;

void main() {
    const uint i     = gl_GlobalInvocationID.x;
    const vec3 point = u_points.at[i].xyz;
    const vec3 cloud = point + u_toSun * ((CLOUD_MIDDLE - point.y) / u_toSun.y);
    float through = 1.0;
    if (hasClouds()) cloudsOver(vec3(0.0), normalize(cloud - u_eye), vec3(0.0), through);
    u_points.at[i] = vec4(cloudShade(point, u_toSun), through, 0.0, 0.0);
}

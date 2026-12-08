/** The Forward+ cluster cull: one invocation per cluster, which writes a bit for each light and each reflection probe that reaches its view-space box. */

#include "depth.glsl"

#define CLUSTER_GRID_WRITE
#include "cluster_grid.glsl"
#include "probes.glsl"

layout(local_size_x = GROUP_CLUSTERS) in;

#include "camera.glsl"

uniform int u_probeCount;  ///< Of u_probes, at most a bit each.

float sqDistPointAABB(vec3 p, vec3 mn, vec3 mx) {
    vec3 d = max(max(mn - p, p - mx), vec3(0.0));
    return dot(d, d);
}

/// Whether a spot's cone misses the sphere @p center, @p radius (Wronski, "Cull that cone"). @p cosA and @p sinA are its half-angle's, @p range its length.
bool coneMissesSphere(vec3 apex, vec3 axis, float cosA, float sinA, float range, vec3 center, float radius) {
    vec3  v       = center - apex;
    float along   = dot(v, axis);
    float across  = sqrt(max(dot(v, v) - along * along, 0.0));
    float closest = cosA * across - along * sinA;
    return closest > radius || along > radius + range || along < -radius;
}

/// Whether @p light reaches the view-space box @p mn to @p mx; a directional one reaches all.
bool reaches(Light light, vec3 mn, vec3 mx) {
    int type = int(light.position.w);
    if (type == LIGHT_DIRECTIONAL) return true;
    vec3  apex  = (u_camera.view * vec4(light.position.xyz, 1.0)).xyz;
    float range = light.direction.w;
    if (sqDistPointAABB(apex, mn, mx) > range * range) return false;
    if (type != LIGHT_SPOT) return true;
    // spot.xy: the cone's scale, and -cos(outer) times it.
    float cosA = clamp(-light.spot.y / max(light.spot.x, 1e-6), -1.0, 1.0);
    vec3  axis = normalize(mat3(u_camera.view) * light.direction.xyz);
    return !coneMissesSphere(apex, axis, cosA, sqrt(1.0 - cosA * cosA), range, 0.5 * (mn + mx), 0.5 * length(mx - mn));
}

/// Whether @p probe's box, by the view-space box around it, meets the one @p mn to @p mx.
bool reaches(ProbeEntry probe, vec3 mn, vec3 mx) {
    mat3 turn   = mat3(u_camera.view);
    vec3 center = (u_camera.view * vec4(probe.center.xyz, 1.0)).xyz;
    vec3 extent = mat3(abs(turn[0]), abs(turn[1]), abs(turn[2])) * probe.extents.xyz;
    return all(lessThanEqual(center - extent, mx)) && all(greaterThanEqual(center + extent, mn));
}

void main() {
    uint ci = gl_GlobalInvocationID.x;
    if (ci >= uint(NUM_CLUSTERS)) return;

    uint x = ci % uint(CLUSTER_X);
    uint y = (ci / uint(CLUSTER_X)) % uint(CLUSTER_Y);
    uint z = ci / uint(CLUSTER_X * CLUSTER_Y);

    vec2 tile   = 1.0 / vec2(CLUSTER_X, CLUSTER_Y);  // In screen fractions.
    vec3 minRay = nearPlaneAt(vec2(x,      y)      * tile);
    vec3 maxRay = nearPlaneAt(vec2(x + 1u, y + 1u) * tile);

    float sliceNear = sliceToViewDepth(float(z),      u_camera.zNear, u_camera.zFar, float(CLUSTER_Z));
    float sliceFar  = sliceToViewDepth(float(z + 1u), u_camera.zNear, u_camera.zFar, float(CLUSTER_Z));

    // On a plane of constant depth the tile's other two corners lie between these.
    vec3 p0 = viewPointOnRay(minRay, sliceNear);
    vec3 p1 = viewPointOnRay(minRay, sliceFar);
    vec3 p2 = viewPointOnRay(maxRay, sliceNear);
    vec3 p3 = viewPointOnRay(maxRay, sliceFar);
    vec3 mn = min(min(p0, p1), min(p2, p3));
    vec3 mx = max(max(p0, p1), max(p2, p3));

    for (int word = 0; word < LIGHT_WORDS; ++word) {
        int  first = word * 32;
        uint bits  = 0u;
        for (int i = first; i < min(first + 32, u_lights.lightCount); ++i) {
            if (reaches(u_lights.lights[i], mn, mx)) bits |= 1u << (i - first);
        }
        u_clusters.clusters[ci].lights[word] = bits;
    }

    uint probes = 0u;
    for (int p = 0; p < u_probeCount; ++p) {
        if (reaches(u_probes.probes[p], mn, mx)) probes |= 1u << p;
    }
    u_clusters.clusters[ci].probes = probes;
}

/** The Forward+ cluster grid: which of the frame's lights and reflection probes reach each cluster. Define CLUSTER_GRID_WRITE before including it for a writeonly grid. */

#include "depth.glsl"
#include "lights.glsl"

/// What reaches a cluster, a bit for each.
struct Cluster {
    uint lights[LIGHT_WORDS];  ///< By their places in u_lights.
    uint probes;               ///< By their places in u_probes.
};

#ifdef CLUSTER_GRID_WRITE
layout(std430, binding = SSBO_CLUSTER_GRID) writeonly buffer ClusterGrid {
    Cluster clusters[];
} u_clusters;
#else
layout(std430, binding = SSBO_CLUSTER_GRID) readonly buffer ClusterGrid {
    Cluster clusters[];
} u_clusters;

const int EVERY_LIGHT = -1;  ///< In place of a cluster, for an eye without clusters.

/// The first light from @p from on that reaches either cluster of @p ci; u_lights.lightCount for none.
int nextLight(ivec2 ci, int from) {
    for (int word = from / 32; word * 32 < u_lights.lightCount; ++word) {
        uint bits = u_clusters.clusters[ci.x].lights[word] | u_clusters.clusters[ci.y].lights[word];
        bits &= ~0u << (from & 31);
        if (bits != 0u) return word * 32 + findLSB(bits);
        from = 0;
    }
    return u_lights.lightCount;
}

/// The first light from @p from on that reaches cluster @p ci; u_lights.lightCount for none.
int nextLight(int ci, int from) {
    return ci == EVERY_LIGHT ? from : nextLight(ivec2(ci), from);
}

/// The probes that reach cluster @p ci, for probeLight; none for an eye without clusters.
uint clusterProbes(int ci) {
    return ci == EVERY_LIGHT ? 0u : u_clusters.clusters[ci].probes;
}
#endif

/// The cluster of @p screenUV (0..1) at linear view depth @p viewDepth, sliced as the cull slices.
int clusterIndex(vec2 screenUV, float viewDepth, float zNear, float zFar) {
    uint  tx    = uint(clamp(screenUV.x * float(CLUSTER_X), 0.0, float(CLUSTER_X - 1)));
    uint  ty    = uint(clamp(screenUV.y * float(CLUSTER_Y), 0.0, float(CLUSTER_Y - 1)));
    float slice = viewDepthToSlice(viewDepth, zNear, zFar, float(CLUSTER_Z));
    uint  tz    = uint(clamp(floor(slice), 0.0, float(CLUSTER_Z - 1)));
    return int(tx + ty * uint(CLUSTER_X) + tz * uint(CLUSTER_X * CLUSTER_Y));
}

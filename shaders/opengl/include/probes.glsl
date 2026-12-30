/** Local reflection probes, a cube-array layer each, in boxes. They blend over the sky smallest box first, each covering only what the ones before it left, so that a room's probe wins inside the room. */

layout(binding = PROBE_SLOT_IRRADIANCE) uniform samplerCubeArray u_probeIrr;
layout(binding = PROBE_SLOT_PREFILTER)  uniform samplerCubeArray u_probePref;

const uint NO_PROBES = 0u;  ///< In place of a cluster's (clusterProbes), for light that leaves the probes out.

/// GpuProbe (src/backend/opengl/offline/gl_probe_manager.h).
struct ProbeEntry {
    vec4 center;
    vec4 extents;
    vec4 params;
};
layout(std140, binding = UBO_PROBES) uniform ProbeBlock {
    ProbeEntry probes[MAX_PROBES];
} u_probes;

/// Per cube-array layer, the sky its center sees (shaders/opengl/offline/probe_sky): x the sky's weight in its capture, y that of every direction above the horizon.
layout(std140, binding = UBO_PROBE_SKY) uniform ProbeSkyBlock {
    vec4 b_probeSky[MAX_PROBES + 1];
};

/// The share of the sky that probe @p p's center sees, as a texel there facing up would.
float probeSkySeen(int p) {
    const vec2 sky = b_probeSky[int(u_probes.probes[p].params.y)].xy;
    return sky.y > 0.0 ? sky.x / sky.y : 1.0;
}

/// Parallax box correction: the direction from the box center to where @p R leaves the box.
vec3 probeParallax(vec3 R, vec3 worldPos, vec3 center, vec3 extents) {
    vec3  boxMin = center - extents;
    vec3  boxMax = center + extents;
    vec3  invR   = 1.0 / R;
    vec3  t1     = (boxMin - worldPos) * invR;
    vec3  t2     = (boxMax - worldPos) * invR;
    vec3  tFar   = max(t1, t2);
    float t      = min(min(tFar.x, tFar.y), tFar.z);
    return (worldPos + R * t) - center;
}

/// 1 deep inside, fading to 0 at the face over @p falloff. A falloff of 0 is held a thousandth wide, as smoothstep's edges must differ.
float probeWeight(vec3 worldPos, vec3 center, vec3 extents, float falloff) {
    vec3  d = abs(worldPos - center) / max(extents, vec3(1e-3));
    float m = max(max(d.x, d.y), d.z);
    return 1.0 - smoothstep(1.0 - max(falloff, 1e-3), 1.0, m);
}

/// Probe @p p's share of @p worldPos, of what the boxes before it left uncovered. Adds it to @p covered.
float probeShare(int p, vec3 worldPos, inout float covered) {
    ProbeEntry probe = u_probes.probes[p];
    float weight = probeWeight(worldPos, probe.center.xyz, probe.extents.xyz, probe.params.x);
    float share  = weight * (1.0 - covered);
    covered += max(share, 0.0);
    return share;
}

/// What the probes give a point, each covering probe by its share.
struct ProbeLight {
    vec3  irradiance;  ///< Over PI.
    float sky;         ///< probeSkySeen's.
    float covered;     ///< 0 outside every box.
};

/// Adds probe @p p's irradiance around @p n and the sky its center sees to @p light, at @p share.
void addProbeLight(inout ProbeLight light, int p, float share, vec3 n) {
    light.irradiance += texture(u_probeIrr, vec4(n, u_probes.probes[p].params.y)).rgb * share;
    light.sky        += probeSkySeen(p) * share;
}

/// The light that @p probes, a bit each, give @p worldPos around @p n.
ProbeLight probeLight(uint probes, vec3 worldPos, vec3 n) {
    ProbeLight light = ProbeLight(vec3(0.0), 0.0, 0.0);
    for (; probes != 0u && light.covered < 0.999; probes &= probes - 1u) {
        const int   p     = findLSB(probes);
        const float share = probeShare(p, worldPos, light.covered);
        if (share > 0.0) addProbeLight(light, p, share, n);
    }
    return light;
}

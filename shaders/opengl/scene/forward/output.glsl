/** What a forward fragment writes: its color fogged at its own depth and the reflection pass's inputs (GLTarget, Layout::Scene), or in a debug view a part of it. */

#include "color.glsl"
#include "constants.glsl"
#include "fragment_fog.glsl"
#include "surface.glsl"

layout(location = OUT_COLOR) out vec4 FragColor;

/// The reflection pass's inputs, products, so that the pass subtracts exactly what was added; alpha is what a transparent surface blends by. An opaque surface's color holds one more in its alpha: how much of the sky's own reflection the environment's light left it.
layout(location = OUT_REFLECT_WEIGHT) out vec4 ReflectWeight;  ///< rgb: the split-sum weight a trace replaces (traceFade); a: the lobe's roughness, its widest axis.
layout(location = OUT_REFLECT_ENV) out vec4 ReflectEnv;        ///< rgb: that weight times the probe or sky radiance.

uniform int u_renderMode;       ///< A MODE_* debug view; 0 everywhere but the main view.
uniform int u_wirePass;         ///< 1 on the Wireframe view's second draw, of its lines alone.
uniform int u_alphaToCoverage;  ///< 1 while alpha-to-coverage is on for a cutout.

const vec3  WIRE_COLOR = vec3(0.0);
const float WIRE_ALPHA = 0.55;

const float TRACE_LOBE_GAP = 0.25;  ///< How much rougher than the trace a lobe keeps its environment's blur whole.
/// The share of a lobe of @p roughness that the one reflection trace, at @p traceLobe, stands for.
float traceShare(float roughness, float traceLobe) {
    return clamp(1.0 - (roughness - traceLobe) / TRACE_LOBE_GAP, 0.0, 1.0);
}

/// The share of its environment's reflection a trace may replace on a material of @p roughness: all of a near-mirror's, none at SSR_MAX_ROUGHNESS, fading so that a roughness map crossing it draws no contour.
float traceFade(float roughness) {
    return 1.0 - smoothstep(0.75 * SSR_MAX_ROUGHNESS, SSR_MAX_ROUGHNESS, roughness);
}

/// How much of the fragment a cutout at @p uv covers: a pixel-wide edge for alpha-to-coverage, else whole or cut at half; discards what it cuts away.
float cutoutCoverage(vec2 uv) {
    if (u_material.type != MAT_ALPHA_MASK) return 1.0;
    float a = sampledOpacity(uv);
    float coverage = clamp((a - u_material.alphaCutoff) / max(fwidth(a), 1e-5) + 0.5, 0.0, 1.0);
    if (u_alphaToCoverage == 0) coverage = step(0.5, coverage);
    if (coverage <= 0.0) discard;
    return coverage;
}

/// The Wireframe view's lines, blended over the first draw; the reflection inputs' zero alpha leaves them as they were. Whether it wrote them.
bool writeWire() {
    if (u_wirePass == 0) return false;
    FragColor = vec4(WIRE_COLOR, WIRE_ALPHA);
    return true;
}

/// The material views, the surface raw before any light. Whether it wrote one; the lighting-only view instead turns @p s into a white dielectric.
bool writeSurfaceView(inout Surface s) {
    if (u_renderMode == MODE_ALBEDO)    { FragColor = vec4(linearToSrgb(s.albedo), 1.0); return true; }
    if (u_renderMode == MODE_ROUGHNESS) { FragColor = vec4(vec3(s.roughness), 1.0); return true; }
    if (u_renderMode == MODE_METALNESS) { FragColor = vec4(vec3(s.metallic), 1.0); return true; }
    if (u_renderMode == MODE_LIGHTING_ONLY) {
        s.albedo   = vec3(1.0);
        s.metallic = 0.0;
        s.emission = vec3(0.0);
    }
    return false;
}

/// An unlit material's color, fogged under @p covered (coveredWay). Whether it is one.
bool writeUnlit(Surface s, float covered) {
    if (u_material.type != MAT_UNLIT) return false;
    vec4 fog = fragmentFog(covered);
    FragColor = vec4((s.albedo + s.emission) * fog.a + fog.rgb, s.opacity);
    return true;
}

/// The Light Clusters view: green to yellow to red over the doublings of the cluster's light count, red at MAX_LIGHTS.
vec3 clusterHeat(uint count) {
    float t    = 3.0 * log2(1.0 + float(count)) / log2(1.0 + float(MAX_LIGHTS));
    vec3  heat = mix(vec3(0.02, 0.10, 0.02), vec3(0.15, 0.85, 0.15), clamp(t, 0.0, 1.0));
    heat       = mix(heat, vec3(0.95, 0.85, 0.10), clamp(t - 1.0, 0.0, 1.0));
    return mix(heat, vec3(0.95, 0.10, 0.10), clamp(t - 2.0, 0.0, 1.0));
}

/// The lighting views: the environment's light @p ambient, the direct @p direct, or the @p count of the cluster's lights. Whether it wrote one.
bool writeLightView(vec3 ambient, vec3 direct, uint count) {
    if (u_renderMode == MODE_GI_ONLY)     { FragColor = vec4(ambient, 1.0); return true; }
    if (u_renderMode == MODE_DIRECT_ONLY) { FragColor = vec4(direct, 1.0); return true; }
    if (u_renderMode == MODE_CLUSTERS)    { FragColor = vec4(clusterHeat(count), 1.0); return true; }
    return false;
}

/// @p lit fogged by @p fog (fragmentFog). The reflection inputs lose what the color loses, and keep only what a trace of a lobe as rough as @p tracedAs replaces.
vec3 fogged(vec3 lit, vec4 fog, float tracedAs) {
    float replaced = fog.a * traceFade(tracedAs);
    ReflectWeight.rgb *= replaced;
    ReflectEnv.rgb    *= replaced;
    return lit * fog.a + fog.rgb;
}

/// Writes @p color, a transparent surface's at @p opacity and a cutout's at its @p coverage.
void writeColor(vec3 color, float opacity, float coverage) {
    // Clamped to what RGBA16F holds: past it a channel becomes infinity.
    float outAlpha = (u_material.type == MAT_TRANSPARENT) ? opacity : coverage;
    if (u_material.type == MAT_OPAQUE) outAlpha = ReflectEnv.a;
    FragColor = vec4(min(color, vec3(HALF_MAX)), outAlpha);

    // Blends zero at its opacity over the inputs behind, roughness masked off, dimming them as it dims everything behind.
    if (u_material.type == MAT_TRANSPARENT) {
        ReflectWeight = vec4(0.0, 0.0, 0.0, outAlpha);
        ReflectEnv    = vec4(0.0, 0.0, 0.0, outAlpha);
    }

    // Never traced: the prepass skips cutouts, so the G-buffer under one holds the surface behind.
    if (u_material.type == MAT_ALPHA_MASK) {
        ReflectWeight = vec4(0.0);
        ReflectEnv    = vec4(0.0);
    }
}

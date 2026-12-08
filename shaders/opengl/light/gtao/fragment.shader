/** Ground-Truth Ambient Occlusion (Jimenez et al. 2016), in view space from the G-buffer normal and the prefiltered depth mips: per slice it sweeps horizons both ways and integrates the cosine-weighted visible arc. A pixel of a viewmodel is placed by the viewmodel's projection, and only its own layer occludes it (depth_chain.glsl). Drawn at half size, each pixel standing for the scene texel at the corner of its 2x2. */

out vec4 FragColor;  ///< r the encoded visibility, gb the octahedral bent normal in view space.

/// Linear view depth, as a mip chain (depth_chain.glsl).
layout(binding = POST_SLOT_AO_DEPTH)      uniform sampler2D u_depthMips;

uniform float u_maxMip;  ///< The chain's last level.

const int SLICES = 2;
const int STEPS  = 4;

/// Taken off each horizon cosine, so that a flat surface's own depth steps do not occlude it.
const float HORIZON_BIAS = 0.03;

#include "constants.glsl"
#include "basis.glsl"
#include "noise.glsl"
#include "camera.glsl"

#include "scene_gbuffer.glsl"
#include "depth_chain.glsl"
#include "visibility.glsl"

/// The closed-form cosine-weighted visibility between V and a horizon at signed angle @p h, for a normal at signed angle @p n, both in the slice plane from V.
float arc(float h, float n) {
    return 0.25 * (-cos(2.0 * h - n) + cos(n) + 2.0 * h * sin(n));
}

/// Screen @p uv and linear view depth @p z to a view-space position, for a symmetric projection; @p lens is its projection[0][0] and projection[1][1].
vec3 viewPosFromLinearDepth(vec2 uv, float z, vec2 lens, bool perspective) {
    vec2 spread = perspective ? vec2(z / lens.x, z / lens.y) : vec2(1.0 / lens.x, 1.0 / lens.y);
    return vec3((uv * 2.0 - 1.0) * spread, -z);
}

/// The inverse of viewPosFromLinearDepth.
vec2 viewToUV(vec3 p, vec2 lens, bool perspective) {
    vec2 ndc = perspective ? lens * p.xy / max(-p.z, 1e-4) : lens * p.xy;
    return ndc * 0.5 + 0.5;
}

/// An occluder's weight by its distance: whole to FALLOFF_START of the radius, then linearly to none at it (XeGTAO's falloff).
float gtaoFalloff(float len) {
    const float FALLOFF_START = 0.385;
    return clamp((GTAO_RADIUS - len) / (GTAO_RADIUS * (1.0 - FALLOFF_START)), 0.0, 1.0);
}

/// One side's horizon cosine @p best, raised by the step at @p at, read at @p mip on P's layer, as far as its falloff lets it count from @p low. A step off the screen leaves it.
float horizonAt(vec2 at, float mip, vec3 P, bool onViewmodel, vec2 lens, vec3 V, float low, float best) {
    if (!(all(greaterThanEqual(at, vec2(0.0))) && all(lessThanEqual(at, vec2(1.0))))) return best;
    const float z    = depthOnLayer(textureLod(u_depthMips, at, mip).r, onViewmodel);
    const vec3  sh   = viewPosFromLinearDepth(at, z, lens, cameraIsPerspective()) - P;
    const float len  = length(sh);
    const float c    = dot(sh, V) / max(len, 1e-4) - HORIZON_BIAS;
    return max(best, mix(low, c, gtaoFalloff(len)));
}

void main() {
    bool perspective = cameraIsPerspective();

    const ivec2 texel = ivec2(gl_FragCoord.xy) * 2;
    const vec2  uv    = (vec2(texel) + 0.5) / vec2(textureSize(u_depthMips, 0));
    const float stored      = texelFetch(u_depthMips, texel, 0).r;
    const bool  onViewmodel = isViewmodelDepth(stored);
    const float z           = abs(stored);
    if (z >= SKY_DEPTH) { FragColor = vec4(encodeVisibility(1.0), 0.0, 0.0, 1.0); return; }

    const mat4 projection = onViewmodel ? u_camera.viewmodelProjection : u_camera.projection;
    const vec2 lens       = vec2(projection[0][0], projection[1][1]);
    vec3 P = viewPosFromLinearDepth(uv, z, lens, perspective);
    vec3 N = sceneNormalAt(texel);
    vec3 V = perspective ? normalize(-P) : vec3(0.0, 0.0, 1.0);

    // Slices turn evenly about V, not about the screen's axis, so that an open wall at a wide view's edge does not read occluded.
    vec3 across1, across2;
    basisAcross(V, across1, across2);

    float noise      = effectNoise(gl_FragCoord.xy, NOISE_GTAO);
    float visibility = 0.0;
    vec3  bent       = vec3(0.0);  // The average unoccluded direction.

    for (int s = 0; s < SLICES; ++s) {
        float phi  = (float(s) + noise) * (PI / float(SLICES));
        vec3  dir3 = across1 * cos(phi) + across2 * sin(phi);

        // The slice's screen line, capped at a quarter of the frame's height. A radius reaching past the eye's plane projects back the wrong way, so it then runs the way a short step does.
        const float cap      = 0.25 * u_camera.viewport.y;
        const vec3  reached  = P + dir3 * GTAO_RADIUS;
        const bool  pastEye  = perspective && reached.z > -1e-5;
        const vec3  aim      = pastEye ? P + dir3 * (0.01 * -P.z) : reached;
        vec2        radiusUV = viewToUV(aim, lens, perspective) - uv;
        const float reach    = length(radiusUV * u_camera.viewport);
        if (reach < 1e-6 || (!pastEye && reach < 1e-3)) continue;
        radiusUV *= pastEye ? cap / reach : min(1.0, cap / reach);

        // The slice plane spans V and dir3; n is the projected normal's signed angle from V.
        vec3 sliceN = normalize(cross(dir3, V));

        vec3  projN    = N - sliceN * dot(N, sliceN);
        float projNLen = length(projN);
        if (projNLen < 1e-4) continue;

        float sgn      = sign(dot(dir3, projN));
        float n        = sgn * acos(clamp(dot(projN, V) / projNLen, -1.0, 1.0));

        // The highest horizon cosine per side, from the hemisphere's edge that a faded occluder falls back to (XeGTAO's low horizon).
        float low1      = cos(n - 0.5 * PI);
        float low2      = cos(n + 0.5 * PI);
        float cHorizon1 = low1;  // -dir side
        float cHorizon2 = low2;  // +dir side
        for (int t = 1; t <= STEPS; ++t) {
            float st  = (float(t) - 0.5 * noise) / float(STEPS);
            vec2  off = radiusUV * st;

            // Far steps read coarser levels; 3.3 puts the first coarser level at ten pixels.
            float mip = clamp(log2(length(off * u_camera.viewport)) - 3.3, 0.0, u_maxMip);

            cHorizon2 = horizonAt(uv + off, mip, P, onViewmodel, lens, V, low2, cHorizon2);
            cHorizon1 = horizonAt(uv - off, mip, P, onViewmodel, lens, V, low1, cHorizon1);
        }

        // Horizon cosines to signed angles, clamped to the normal's hemisphere.
        float h1 = n + max(-acos(clamp(cHorizon1, -1.0, 1.0)) - n, -0.5 * PI);
        float h2 = n + min( acos(clamp(cHorizon2, -1.0, 1.0)) - n,  0.5 * PI);
        visibility += projNLen * (arc(h1, n) + arc(h2, n));

        // The visible arc's bisector, weighted like the visibility.
        float bentAngle = (h1 + h2) * 0.5;
        bent += projNLen * (V * cos(bentAngle) + dir3 * sin(bentAngle));
    }

    visibility /= float(SLICES);

    // The geometric normal where every slice was degenerate.
    vec3 bentN = (dot(bent, bent) > 1e-8) ? normalize(bent) : N;

    FragColor = vec4(encodeVisibility(visibility), octEncode(bentN), 1.0);
}

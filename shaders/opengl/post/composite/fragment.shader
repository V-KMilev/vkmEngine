in vec2 vUV;
out vec4 FragColor;

layout(binding = COMPOSITE_SLOT_SCENE) uniform sampler2D u_hdr;    ///< Linear HDR.
layout(binding = COMPOSITE_SLOT_BLOOM) uniform sampler2D u_bloom;  ///< Mip 0, every level summed into it.
uniform float u_bloomStrength;  ///< 0 when bloom is unavailable.

// The debug views' inputs, read only when u_renderMode != MODE_LIT.
layout(binding = POST_SLOT_SCENE_DEPTH)   uniform sampler2D u_sceneDepth;
layout(binding = SHADOW_SLOT_ATLAS_2D_RAW) uniform sampler2D u_shadowAtlasRaw;  ///< Stored depth, not a compare; its own unit, as a comparing sampler cannot share one.
uniform int   u_renderMode;  ///< A RenderMode, 0 the final image.
uniform int   u_tonemap;     ///< Which display transform ends the frame (TONEMAP_*).
uniform float u_exposure;    ///< 2^EV the frame is scaled by before the tonemap; 1 as lit.
uniform int   u_dither;      ///< 0 when the upscale dithers the frame in the window.

/// The color grading strip, display values in and out: N squares of N texels side by side, red across a square, green up it, blue from square to square.
layout(binding = COMPOSITE_SLOT_GRADING) uniform sampler2DArray u_grading;
uniform int   u_gradingLayer;
uniform float u_gradingStrength;  ///< 0..1, the graded color's share; 0 with no table.

#include "scene_gbuffer.glsl"
#include "scene_ao.glsl"
#include "depth.glsl"
#include "camera.glsl"
#include "noise.glsl"  // displayDither
#include "fog.glsl"    // fogAt
#include "color.glsl"

/// One intermediate render target, raw (no tonemap).
vec3 debugColor(vec2 uv) {
    if (u_renderMode == MODE_NORMALS) return sceneNormalAt(uv) * 0.5 + 0.5;
    if (u_renderMode == MODE_AMBIENT_OCCLUSION) return vec3(aoAt(uv));
    if (u_renderMode == MODE_BLOOM) return u_bloomStrength > 0.0 ? texture(u_bloom, uv).rgb : vec3(0.0);
    if (u_renderMode == MODE_SHADOW_ATLAS) return vec3(texture(u_shadowAtlasRaw, uv).r);
    if (u_renderMode == MODE_FOG) {
        // In-scattered fog in front of each pixel's opaque surface.
        return fogAt(uv, linearizeViewDepth(texture(u_sceneDepth, uv).r, u_camera.invProjection), 0.0).rgb;
    }
    if (u_renderMode == MODE_DEPTH) {
        // Log-mapped from near (bright) to far (dark): a plain divide by far crushes the geometry to black when far is large.
        float lin = linearizeViewDepth(texture(u_sceneDepth, uv).r, u_camera.invProjection);
        float t   = log2(lin / u_camera.zNear) / log2(u_camera.zFar / u_camera.zNear);
        return vec3(clamp(1.0 - t, 0.0, 1.0));
    }
    // The material views, which the forward pass wrote in place of the color; the sky is no surface.
    if (isFarDepth(texture(u_sceneDepth, uv).r)) return vec3(0.0);
    return texture(u_hdr, uv).rgb;
}

/// Hill's fit of the ACES RRT and ODT (MJP's BakingLab), with no pre-scale.
vec3 tonemapACES(vec3 c) {
    const mat3 IN = mat3(
        0.59719, 0.07600, 0.02840,
        0.35458, 0.90834, 0.13383,
        0.04823, 0.01566, 0.83777
    );
    const mat3 OUT = mat3(
        1.60475, -0.10208, -0.00327,
        -0.53108, 1.10813, -0.07276,
        -0.07367, -0.00605, 1.07602
    );
    vec3 v = IN * c;
    v = (v * (v + 0.0245786) - 0.000090537) / (v * (0.983729 * v + 0.4329510) + 0.238081);
    return clamp(OUT * v, 0.0, 1.0);
}

/// Hable's filmic curve, with his constants.
vec3 hableCurve(vec3 x) {
    const float A = 0.15, B = 0.50, C = 0.10, D = 0.20, E = 0.02, F = 0.30;
    return (x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F) - E / F;
}

/// Hable's curve over the frame pre-scaled by 2.8 and held below the white point, 11.2, which lands on 1.
vec3 tonemapHable(vec3 c) {
    const float WHITE = 11.2;
    return hableCurve(min(max(c, 0.0) * 2.8, vec3(WHITE))) / hableCurve(vec3(WHITE));
}

/// A linear HDR sample bloomed, exposed, tonemapped and sRGB-encoded.
vec3 resolve(vec2 uv) {
    vec3 c = texture(u_hdr, uv).rgb;
#ifdef COVERAGE
    // The scene's color came times its coverage; the tonemap takes the color itself.
    c /= max(texture(u_hdr, uv).a, 1e-4);
#endif
    // Added, not blended: the bloom holds only what passed the threshold, so a blend would darken every pixel away from a bright source.
    if (u_bloomStrength > 0.0) c += texture(u_bloom, uv).rgb * u_bloomStrength;
    c *= u_exposure;

    return linearToSrgb(u_tonemap == TONEMAP_HABLE ? tonemapHable(c) : tonemapACES(c));
}

/// The grading table's point @p at, each of red, green and blue 0..size-1: a texel of the strip.
vec3 gradingPoint(ivec3 at, int size) {
    return texelFetch(u_grading, ivec3(at.b * size + at.r, at.g, u_gradingLayer), 0).rgb;
}

/// A display value through the grading table, blended between its eight nearest points on the texel centers; read texel by texel, as a filter would blend one square into the next.
vec3 grade(vec3 display) {
    int   size = textureSize(u_grading, 0).y;
    vec3  at   = clamp(display, 0.0, 1.0) * float(size - 1);
    ivec3 lo   = ivec3(floor(at));
    ivec3 hi   = min(lo + 1, ivec3(size - 1));
    vec3  t    = at - vec3(lo);
    vec3 nearBlue = mix(
        mix(gradingPoint(ivec3(lo.r, lo.g, lo.b), size), gradingPoint(ivec3(hi.r, lo.g, lo.b), size), t.r),
        mix(gradingPoint(ivec3(lo.r, hi.g, lo.b), size), gradingPoint(ivec3(hi.r, hi.g, lo.b), size), t.r),
        t.g
    );
    vec3 farBlue = mix(
        mix(gradingPoint(ivec3(lo.r, lo.g, hi.b), size), gradingPoint(ivec3(hi.r, lo.g, hi.b), size), t.r),
        mix(gradingPoint(ivec3(lo.r, hi.g, hi.b), size), gradingPoint(ivec3(hi.r, hi.g, hi.b), size), t.r),
        t.g
    );
    return mix(display, mix(nearBlue, farBlue, t.b), u_gradingStrength);
}

void main() {
    // Debug views show the raw buffer, except those the forward pass shades as radiance.
    if (((MODE_SHADED_MASK >> u_renderMode) & 1) == 0) {
        FragColor = vec4(debugColor(vUV), 1.0);
        return;
    }

    // Graded as a screenshot holds the frame, which is what the table was made on.
    vec3 display = resolve(vUV);
    if (u_gradingStrength > 0.0) display = grade(display);
    display = clamp(display, 0.0, 1.0);
    FragColor = vec4(u_dither == 1 ? displayDither(display, gl_FragCoord.xy) : display, 1.0);
#ifdef COVERAGE
    // The scene's own alpha, the color times it: what it covers of the picture it is laid over.
    FragColor.a    = texture(u_hdr, vUV).a;
    FragColor.rgb *= FragColor.a;
#endif
}

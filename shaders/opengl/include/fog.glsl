/** What lies between the eye and a point: the sky's air and, nearer, the froxel fog (shaders/opengl/light/atmosphere/aerial_perspective, shaders/opengl/light/fog/integrate). Each holds the light it scatters toward the eye (rgb) and the transmittance of what is behind (a): a surface is fogged as color * a + rgb, an additive one as color * a. */

#include "bspline.glsl"
#include "depth.glsl"
#include "camera.glsl"

layout(binding = POST_SLOT_FOG_VOLUME)         uniform sampler3D u_fog;
layout(binding = POST_SLOT_AERIAL_PERSPECTIVE) uniform sampler3D u_aerialPerspective;
uniform int   u_hasFog;    ///< 0 when no volume was integrated this frame, and offline.
uniform float u_fogDepth;  ///< The view depth the slices reach.
uniform int   u_hasAir;    ///< 0 when no volume was made this frame, and offline.
uniform float u_airDepth;  ///< The view depth its slices reach.

/// The froxel fog to the point at screen @p uv (0..1) and positive linear @p viewDepth; none without fog.
vec4 localFogAt(vec2 uv, float viewDepth) {
    if (u_hasFog == 1) {
        // Slice z holds the fog up to its far bound, so a point s slices deep reads at (s - 0.5) / Z.
        float slices = float(textureSize(u_fog, 0).z);
        float slice  = viewDepthToSlice(min(viewDepth, u_fogDepth), u_camera.zNear, u_fogDepth, slices);
        float w      = (slice - 0.5) / slices;
        // B-spline filtered across the screen, so that a narrow beam shows no froxel squares.
        vec2 at0, at1, g0, g1;
        bsplineReads(uv, vec2(textureSize(u_fog, 0).xy), at0, at1, g0, g1);
        vec4 near0 = texture(u_fog, vec3(at0.x, at0.y, w));
        vec4 near1 = texture(u_fog, vec3(at1.x, at0.y, w));
        vec4 far0  = texture(u_fog, vec3(at0.x, at1.y, w));
        vec4 far1  = texture(u_fog, vec3(at1.x, at1.y, w));
        return bsplineCombine(g0, g1, near0, near1, far0, far1);
    }
    return vec4(0.0, 0.0, 0.0, 1.0);
}

/// The sky's air to the same point: its light (rgb) and mean transmittance (a).
vec4 airAt(vec2 uv, float viewDepth) {
    if (u_hasAir == 1) {
        // A texel holds the air to its slice's center. Nearer than the first center, the air fades to none at the eye.
        float slices = float(textureSize(u_aerialPerspective, 0).z);
        float slice  = viewDepthToAerialSlice(viewDepth, slices, u_airDepth);
        vec4  air    = texture(u_aerialPerspective, vec3(uv, max(slice, 0.5) / slices));
        return mix(vec4(0.0, 0.0, 0.0, 1.0), air, clamp(slice * 2.0, 0.0, 1.0));
    }
    return vec4(0.0, 0.0, 0.0, 1.0);
}

/// Air and fog in front of the point at screen @p uv and positive linear @p viewDepth.
vec4 fogAt(vec2 uv, float viewDepth) {
    vec4 fog = localFogAt(uv, viewDepth);
    vec4 air = airAt(uv, viewDepth);
    return vec4(air.rgb * fog.a + fog.rgb, air.a * fog.a);
}

/// Air and fog in front of the fragment being shaded.
vec4 fragmentFog() {
    return fogAt(
        gl_FragCoord.xy / u_camera.viewport,
        linearizeViewDepth(gl_FragCoord.z, u_camera.invProjection)
    );
}

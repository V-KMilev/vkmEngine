/** The G-buffer that the depth prepass writes: a view-space normal, without normal maps, and what decals land on it. The sky holds zero, which no surface does. Under alpha-masked geometry, which the prepass skips, a texel holds what is behind. */

#include "normal_codec.glsl"

layout(binding = POST_SLOT_SCENE_GBUFFER) uniform sampler2D u_sceneGBuffer;

/// The texel of a surface: @p n octahedral in the magnitudes, @p landsOn (DECAL_LANDS_* bits) in the signs. No magnitude is under 1/16384, the least a half float holds in full, as a zero could lose its sign.
vec2 gbufferOf(vec3 n, uint landsOn) {
    const vec2 magnitudes = max(octEncode(n), vec2(1.0 / 16384.0));
    return magnitudes * vec2((landsOn & DECAL_LANDS_SCENERY) != 0u ? -1.0 : 1.0, (landsOn & DECAL_LANDS_MOVABLE) != 0u ? -1.0 : 1.0);
}

/// The view-space normal @p texel holds.
vec3 gbufferNormal(vec2 texel) {
    return octDecode(abs(texel));
}

/// Whether a surface wrote @p texel.
bool sceneHasNormal(ivec2 texel) {
    return texelFetch(u_sceneGBuffer, texel, 0).rg != vec2(0.0);
}

/// The view-space normal at @p texel.
vec3 sceneNormalAt(ivec2 texel) {
    return gbufferNormal(texelFetch(u_sceneGBuffer, texel, 0).rg);
}

/// The view-space normal at @p uv, its texel's alone.
vec3 sceneNormalAt(vec2 uv) {
    return gbufferNormal(texture(u_sceneGBuffer, uv).rg);
}

/// Which decals land on the surface at @p texel, as DECAL_LANDS_* bits: none on the sky.
uint sceneLandsOn(ivec2 texel) {
    const vec2 held = texelFetch(u_sceneGBuffer, texel, 0).rg;
    return (held.x < 0.0 ? DECAL_LANDS_SCENERY : 0u) | (held.y < 0.0 ? DECAL_LANDS_MOVABLE : 0u);
}

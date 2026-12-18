/** The G-buffer that the depth prepass writes: an octahedral view-space normal, without normal maps. The sky holds zero, which no visible surface encodes to. Under alpha-masked geometry, which the prepass skips, a texel holds what is behind. */

#include "normal_codec.glsl"

layout(binding = POST_SLOT_SCENE_GBUFFER) uniform sampler2D u_sceneGBuffer;

/// Whether a surface wrote @p texel.
bool sceneHasNormal(ivec2 texel) {
    return texelFetch(u_sceneGBuffer, texel, 0).rg != vec2(0.0);
}

/// The view-space normal at @p texel.
vec3 sceneNormalAt(ivec2 texel) {
    return octDecode(texelFetch(u_sceneGBuffer, texel, 0).rg);
}

/// The view-space normal at @p uv, filtered.
vec3 sceneNormalAt(vec2 uv) {
    return octDecode(texture(u_sceneGBuffer, uv).rg);
}

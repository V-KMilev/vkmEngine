/** The AO target that GTAO writes: r the visibility, gb the bent normal (octahedral, view space). */

#include "normal_codec.glsl"

layout(binding = POST_SLOT_AO) uniform sampler2D u_ao;
uniform int u_hasAO;  ///< 0 when the draw has no AO target.

/// The visibility at @p uv, 1 with no AO target.
float aoAt(vec2 uv) {
    return u_hasAO == 1 ? texture(u_ao, uv).r : 1.0;
}

/// The bent normal at @p uv, in view space. Only valid where u_hasAO is 1.
vec3 bentNormalAt(vec2 uv) {
    return octDecode(texture(u_ao, uv).gb);
}

/** IBL bake: an equirectangular HDR projected onto a cube face, linear in and out (GLCubeConvolver::paint). */
in vec3 vLocalPos;

out vec4 FragColor;

layout(binding = BAKE_SLOT_SOURCE) uniform sampler2DArray u_equirect;
uniform int u_equirectLayer;  ///< The image's layer in its page.

#include "constants.glsl"

/// Longitude and latitude, in radians, to the texture's 0..1 across each.
const vec2 INV_ATAN = vec2(0.5 / PI, 1.0 / PI);

vec2 sampleSphericalMap(vec3 v) {
    vec2 uv = vec2(atan(v.z, v.x), asin(v.y));
    uv *= INV_ATAN;
    uv += 0.5;
    return uv;
}

void main() {
    vec2 uv = sampleSphericalMap(normalize(vLocalPos));

    // The longitude seam is taken out of the footprint, or u's jump across it would pick the coarsest level there.
    vec2 dx = dFdx(uv);
    dx.x -= round(dx.x);
    vec2 dy = dFdy(uv);
    dy.x -= round(dy.x);

    // The level the footprint reads, as GL picks it. Latitude is held half a texel of the coarser level from each pole, so that a pole never reads the other across a wrap.
    vec2  size      = vec2(textureSize(u_equirect, 0).xy);
    float footprint = max(length(dx * size), length(dy * size));
    float lod       = clamp(log2(footprint), 0.0, float(textureQueryLevels(u_equirect) - 1));
    float rows      = max(size.y / exp2(ceil(lod)), 1.0);
    uv.y            = clamp(uv.y, 0.5 / rows, 1.0 - 0.5 / rows);
    FragColor = vec4(textureLod(u_equirect, vec3(uv, float(u_equirectLayer)), lod).rgb, 1.0);
}

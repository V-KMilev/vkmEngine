/** A caster cut by its alpha: an alpha-masked one where the forward pass's cutoff removes it, a transparent one against a dither, so that it casts a share of texels as large as it is opaque. */
#include "surface.glsl"
#include "noise.glsl"

uniform vec2 u_ditherShift;  ///< From this tile's texels to the light's fixed grid, so that a snapping cascade keeps each world texel's dither.

in vec2 vUV;
flat in uint vCaster;

void main() {
    const float a = sampledOpacity(vUV);
    // Each caster its own pattern, so two half-clear panes cast three quarters, not a half.
    vec2  layer  = fract(vec2(0.7548777, 0.5698403) * float(vCaster % 1024u)) * 64.0;
    float dither = effectNoise(gl_FragCoord.xy + u_ditherShift + layer, NOISE_SHADOW);
    if (a < (u_material.type == MAT_TRANSPARENT ? max(dither, 1e-3) : u_material.alphaCutoff)) discard;
}

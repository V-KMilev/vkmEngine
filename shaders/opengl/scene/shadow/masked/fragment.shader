/** A caster cut by its material: an alpha-masked one where the forward pass's cutoff removes it, a transparent one against a dither, so that it casts a share of texels as large as the share of the light that it stops. */
#include "surface.glsl"
#include "noise.glsl"

uniform vec2 u_ditherShift;  ///< From this tile's texels to the light's fixed grid, so that a snapping cascade keeps each world texel's dither.

in vec2 vUV;
flat in uint vCaster;

void main() {
    float stopped = sampledOpacity(vUV);
    float least   = u_material.alphaCutoff;
    if (u_material.type == MAT_TRANSPARENT) {
        stopped *= 1.0 - sampledTransmission(vUV);
        // Each caster its own pattern, so two half-clear panes cast three quarters, not a half.
        vec2 layer = fract(vec2(0.7548777, 0.5698403) * float(vCaster % 1024u)) * 64.0;
        least = max(effectNoise(gl_FragCoord.xy + u_ditherShift + layer, NOISE_SHADOW), 1e-3);
    }
    if (stopped < least) discard;
}

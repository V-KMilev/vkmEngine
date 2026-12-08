/** The upscale's second step: EASU's frame sharpened by FSR 1's RCAS into the window, dithered there for its 8 bits. */
out vec4 FragColor;

layout(binding = UPSCALE_SLOT_SOURCE) uniform sampler2D u_source;  ///< EASU's frame, the viewport's size.
uniform ivec2 u_origin;                                            ///< The viewport's corner in the window.

#include "../fsr1.glsl"
#include "noise.glsl"

void main() {
    vec3 c = fsrRcas(u_source, ivec2(gl_FragCoord.xy) - u_origin, RCAS_SHARPNESS);
    FragColor = vec4(displayDither(c, gl_FragCoord.xy), 1.0);
}

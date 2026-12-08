/** The loading screen's bar (GLLoadingPass): a line of water, running along the filled part and calm along the rest, eased toward the progress. */

#include "constants.glsl"
#include "color.glsl"

in vec2 vUV;

out vec4 FragColor;

uniform float u_opacity;  ///< The screen's, times how far the bar has come in.
uniform float u_time;     ///< Seconds since the screen came up.
uniform vec2  u_size;     ///< The screen, in pixels.
uniform vec4  u_bar;      ///< The bar's band: its center from the bottom left (xy) and its half size (zw), in pixels.
uniform float u_fill;     ///< 0..1.
uniform float u_scale;    ///< Pixels per reference pixel.

const float LINE_WIDTH  = 1.1;   ///< The line's half thickness, in reference pixels.
const float LINE_GLOW   = 4.0;   ///< The reach of the line's glow where filled, in reference pixels.
const float FILL_TONE   = 0.85;  ///< The line's tone where filled.
const float TRACK_TONE  = 0.16;  ///< The line's tone where not filled.
const float WAVE_LENGTH = 46.0;  ///< In reference pixels.
const float WAVE_HIGH   = 0.6;   ///< How high the wave rises where filled, in shares of the band's half height.
const float WAVE_LOW    = 0.18;  ///< How high the wave rises where not filled.
const float WAVE_PACE   = 2.4;   ///< How fast it runs, per second.

float square(float x) {
    return x * x;
}

/// How much of the bar's line covers pixel @p px, anti-aliased by the distance to the curve.
float barAt(vec2 px) {
    const vec2  local = px - u_bar.xy;
    const float along = local.x / u_bar.z * 0.5 + 0.5;
    if (along < 0.0 || along > 1.0) return 0.0;
    const float edge   = 6.0 * u_scale;
    const float front  = u_fill * 2.0 * u_bar.z - u_bar.z;
    const float filled = 1.0 - smoothstep(front - edge, front + edge, local.x);
    const float ends   = smoothstep(0.0, 0.06, along) * smoothstep(1.0, 0.94, along);
    const float rise   = u_bar.w * mix(WAVE_LOW, WAVE_HIGH, filled) * ends;
    // Two waves of their own lengths and paces, so that it rises and falls as water does, not as a sine.
    const float k      = 2.0 * PI / (WAVE_LENGTH * u_scale);
    const float a      = k * local.x - WAVE_PACE * u_time;
    const float b      = 1.83 * k * local.x - 1.37 * WAVE_PACE * u_time + 1.1;
    const float y      = rise * (0.7 * sin(a) + 0.3 * sin(b));
    const float slope  = rise * k * (0.7 * cos(a) + 0.3 * 1.83 * cos(b));
    const float off    = abs(local.y - y) / sqrt(1.0 + slope * slope);
    const float thick  = LINE_WIDTH * u_scale;
    const float line   = 1.0 - smoothstep(thick - 0.75, thick + 0.75, off);
    const float glow   = filled * exp(-off * off / square(LINE_GLOW * u_scale));
    return line * mix(TRACK_TONE, FILL_TONE, filled) + 0.35 * glow;
}

void main() {
    const float bar = clamp(barAt(vUV * u_size), 0.0, 1.0);
    if (bar <= 0.0) discard;
    // The blend mixes display values, so the tone is encoded and reads alike over any backdrop.
    FragColor = vec4(1.0, 1.0, 1.0, linearToSrgb(vec3(bar)).x * u_opacity);
}

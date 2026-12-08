/** One direction of the blur of a preview's contact shadow. The first pass reads the depth seen from under the ground, so what lies on the ground shades it fully and what stands higher less. */
in vec2 vUV;

out vec4 FragColor;

layout(binding = PREVIEW_SLOT_SOURCE) uniform sampler2D u_source;
uniform vec2 u_step;       ///< One texel along the blur, in UV.
uniform int  u_fromDepth;  ///< 1: u_source is the depth seen from under the ground, 1 at the ground and 0 where nothing is.

const int   TAPS  = 9;      ///< On each side.
const float SIGMA = 4.0;    ///< In texels.

float shade(vec2 uv) {
    float value = textureLod(u_source, uv, 0.0).r;
    return u_fromDepth == 1 ? value * value : value;
}

void main() {
    float sum    = shade(vUV);
    float weight = 1.0;
    for (int i = 1; i <= TAPS; ++i) {
        float w = exp(-0.5 * float(i * i) / (SIGMA * SIGMA));
        sum    += w * (shade(vUV + u_step * float(i)) + shade(vUV - u_step * float(i)));
        weight += 2.0 * w;
    }
    FragColor = vec4(vec3(sum / weight), 1.0);
}

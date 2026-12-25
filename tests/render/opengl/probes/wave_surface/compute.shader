/**
 * Where waves.glsl moves the water resting at a point, and the normal there, to compare with WaveSurface. A point takes two rows: its rest point, which the offset replaces, then its normal.
 */
layout(local_size_x = 64) in;

#include "../../../../../shaders/opengl/include/waves.glsl"

layout(std430, binding = 0) buffer Rows {
    vec4 at[];
} u_rows;

uniform float u_share;  // of the waves

void main() {
    const uint i = gl_GlobalInvocationID.x;
    if (i % 2u != 0u) return;
    const WavePoint water = wavesAt(u_rows.at[i].xy, u_share);
    u_rows.at[i]      = vec4(water.offset, 1.0);
    u_rows.at[i + 1u] = vec4(normalize(cross(water.alongZ, water.alongX)), 0.0);
}

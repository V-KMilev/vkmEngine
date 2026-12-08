/** A vertex stage for a fullscreen pass: one triangle made from gl_VertexID, 3 vertices drawn with no vertex buffer. vUV spans 0..1 across the screen. */

out vec2 vUV;

void main() {
    vUV = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(vUV * 2.0 - 1.0, 0.0, 1.0);
}

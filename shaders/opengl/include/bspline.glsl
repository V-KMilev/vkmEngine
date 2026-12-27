/** A cubic B-spline filter, whole or from four bilinear reads (Sigg and Hadwiger, GPU Gems 2 ch. 20). Unlike bilinear it is smooth across texels, so a magnified texture shows no texel squares. */

/// The weights of the four texels round a point, along each axis; @p f is how far it lies past the second.
void bsplineWeights(vec2 f, out vec2 w0, out vec2 w1, out vec2 w2, out vec2 w3) {
    const vec2 g = 1.0 - f;
    w0 = g * g * g / 6.0;
    w1 = 2.0 / 3.0 - f * f * (1.0 - 0.5 * f);
    w2 = 2.0 / 3.0 - g * g * (1.0 - 0.5 * g);
    w3 = f * f * f / 6.0;
}

/// How fast those change over a texel.
void bsplineSlopes(vec2 f, out vec2 d0, out vec2 d1, out vec2 d2, out vec2 d3) {
    const vec2 g = 1.0 - f;
    d0 = -0.5 * g * g;
    d1 = f * (1.5 * f - 2.0);
    d2 = g * (2.0 - 1.5 * g);
    d3 = 0.5 * f * f;
}

/// Where to read a texture @p size texels across for the B-spline at @p uv: two points along each axis (at0, at1) and their weights (g0, g1).
void bsplineReads(vec2 uv, vec2 size, out vec2 at0, out vec2 at1, out vec2 g0, out vec2 g1) {
    const vec2 st   = uv * size - 0.5;
    const vec2 cell = floor(st);
    vec2 w0, w1, w2, w3;
    bsplineWeights(st - cell, w0, w1, w2, w3);
    g0  = w0 + w1;
    g1  = w2 + w3;
    at0 = (cell - 0.5 + w1 / g0) / size;
    at1 = (cell + 1.5 + w3 / g1) / size;
}

/// The filtered value from the four reads, near at at0.y and far at at1.y.
vec4 bsplineCombine(vec2 g0, vec2 g1, vec4 near0, vec4 near1, vec4 far0, vec4 far1) {
    return g0.y * (g0.x * near0 + g1.x * near1) + g1.y * (g0.x * far0 + g1.x * far1);
}

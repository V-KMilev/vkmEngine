/** The rings that the deep snow is laid out in round the eye (GLSnow), each twice as coarse as the one inside it. */

uniform mat4 u_snowFirsts;  ///< A column a ring: xy the first corner of its cells, in texels of the ground from the world's zero.

/// The ways from a corner to those beside it, and from a cell to its edges.
const ivec2 SNOW_WAYS[4] = ivec2[](ivec2(1, 0), ivec2(0, 1), ivec2(-1, 0), ivec2(0, -1));

ivec2 snowFirst(int ring) {
    return ivec2(u_snowFirsts[ring].xy);
}

/// Between the corners of ring @p ring, in meters.
float snowCellSize(int ring) {
    return SNOW_TEXEL * float(1 << ring);
}

/// Where the corner @p corner of ring @p ring is, on X and Z.
vec2 snowCornerPlace(int ring, vec2 corner) {
    return SNOW_TEXEL * (vec2(snowFirst(ring)) + 0.5) + snowCellSize(ring) * corner;
}

/// Whether @p cell of ring @p ring is drawn, and not left to the ring inside it.
bool snowCellDrawn(int ring, ivec2 cell) {
    if (ring == 0) return true;
    const ivec2 within = cell - (snowFirst(ring - 1) - snowFirst(ring)) / (1 << ring);
    return min(within.x, within.y) < 0 || max(within.x, within.y) >= SNOW_CELLS / 2;
}

/** What the surface of deep snow hangs on (GLSnow): knots at the corners of each ring's cells, one on the top of a place and one on the ground under that. What a knot joins beside it and where its surface ends is said once, by the knot, so that the cells on both sides of an edge agree. */

#include "constants.glsl"
#include "snow_rings.glsl"

/// The knots of a corner. 0 stands for none.
const int SNOW_ON_TOP    = 1;
const int SNOW_UNDER_TOP = 2;

const float SNOW_RIM  = SNOW_TEXEL;  ///< So far in from an edge the snow has risen to its whole depth, in meters.
const float SNOW_SINK = 0.02;        ///< So far under bare ground its surface is drawn at least, in meters, so that it ends in the ground and not over it.

struct SnowKnot {
    float height;   ///< Of the surface, but for its rim, in meters, SNOW_NONE for no knot.
    float deep;     ///< How deep the snow under it is, but for its rim, in meters. Under 0 none lies there, and its slope comes out so far under the ground.
    float inside;   ///< How far in from an edge of what it lies on, in meters, SNOW_RIM at the most.
    uint  face;     ///< X and Z of the way it faces, but for its rim (packSnorm2x16).
    uint  outward;  ///< X and Z of the way out over the edges close by (packSnorm2x16), shorter where they face apart.
    uint  joins;    ///< The knot it joins on each of SNOW_WAYS, two bits a way.
    uint  ends[4];  ///< On a way where it joins none, the place its surface ends at (packHalf2x16): x how much higher the ground is there, in meters, y how far off, in cells, and less than 0 where that is in a wall.
    uint  edges;    ///< Which way each edge that it ends at faces, a byte a way (snowTurn).
};

layout(std430, binding = SSBO_SNOW_KNOTS) SNOW_KNOTS_ACCESS buffer SnowKnots { SnowKnot b_snowKnots[]; };

/// The way @p outward on X and Z as a byte, a share of a whole turn.
uint snowTurn(vec2 outward) {
    return uint(int(round(256.0 * atan(outward.y, outward.x) / (2.0 * PI)))) & 255u;
}

/// Which way the edge faces that @p knot ends at on @p way, on X and Z.
vec2 snowEdgeFaces(SnowKnot knot, int way) {
    const float turn = 2.0 * PI * float(knot.edges >> (8 * way) & 255u) / 256.0;
    return vec2(cos(turn), sin(turn));
}

/// The corner @p i of a cell, from its first: (0, 0), (1, 0), (0, 1) and (1, 1).
ivec2 snowCornerOf(int i) {
    return ivec2(i & 1, i >> 1);
}

/// Which of SNOW_WAYS leads from the corner @p from of a cell to the corner @p to beside it.
int snowWayTo(int from, int to) {
    return (from ^ to) == 1 ? 2 * (from & 1) : 1 + (from & 2);
}

/// Where the knot @p which of the corner @p corner of ring @p ring stands.
int snowKnotIndex(int ring, ivec2 corner, int which) {
    const int side = SNOW_CELLS + 1;
    return ((2 * ring + which - 1) * side + corner.y) * side + corner.x;
}

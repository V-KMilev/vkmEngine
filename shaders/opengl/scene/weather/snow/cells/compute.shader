/** Lays the cells between a ring's knots (snow/knots): which of them each cell's surfaces hang on. A group lays a block. */

#define SNOW_KNOTS_ACCESS readonly
#include "snow_knots.glsl"
#define SNOW_BLOCKS_ACCESS writeonly
#include "snow_cells.glsl"

layout(local_size_x = SNOW_BLOCK, local_size_y = SNOW_BLOCK) in;

uniform int u_ring;

const int CELLS = SNOW_BLOCK * SNOW_BLOCK;

/// How deep and how high the surfaces of each cell reach.
shared float s_lows[CELLS];
shared float s_highs[CELLS];

SnowKnot knotAt(int i, int which) {
    return b_snowKnots[snowKnotIndex(u_ring, ivec2(gl_GlobalInvocationID.xy) + snowCornerOf(i), which)];
}

/// The knot of the corner @p to that the knot @p which of the corner @p from joins, 0 for none or from none.
int joinedTo(int from, int which, int to) {
    return which == 0 ? 0 : int(knotAt(from, which).joins >> (2 * snowWayTo(from, to))) & 3;
}

/// The surface that hangs on the knot @p which of the corner @p first: its knot at each corner, 0 for none.
ivec4 surfaceOn(int first, int which) {
    const int x      = first ^ 1;
    const int z      = first ^ 2;
    const int across = first ^ 3;
    ivec4 on = ivec4(0);
    on[first]  = which;
    on[x]      = joinedTo(first, which, x);
    on[z]      = joinedTo(first, which, z);
    on[across] = joinedTo(x, on[x], across);
    if (on[across] == 0) on[across] = joinedTo(z, on[z], across);
    if (on[x] == 0) on[x] = joinedTo(across, on[across], x);
    if (on[z] == 0) on[z] = joinedTo(across, on[across], z);
    return on;
}

/// Has the box of this cell hold the surface @p on, and says whether that has to be cut finely: 1, or 0 where it may be drawn whole.
uint hold(ivec4 on) {
    const int own = int(gl_LocalInvocationIndex);
    bool fine = false;
    bool lies = false;  // Snow lies in it,
    bool ends = false;  // and comes down to bare ground.
    for (int i = 0; i < 4; ++i) {
        if (on[i] == 0) {
            // It comes to this corner from both sides, and may end there at two heights.
            if (on[i ^ 1] != 0 && on[i ^ 2] != 0) fine = true;
            continue;
        }
        const SnowKnot knot   = knotAt(i, on[i]);
        const float    ground = knot.height - knot.deep;
        lies = lies || knot.deep > 0.0;
        ends = ends || knot.deep <= 0.0;
        s_lows[own]  = min(s_lows[own], ground);
        s_highs[own] = max(s_highs[own], knot.height);
        if (knot.inside < SNOW_RIM) fine = true;
        for (int axis = 1; axis <= 2; ++axis) {
            if (on[i ^ axis] != 0) {
                // It hangs together over the other corners, and is torn here.
                if (joinedTo(i, on[i], i ^ axis) == 0) fine = true;
                continue;
            }
            const vec2 end = unpackHalf2x16(knot.ends[snowWayTo(i, i ^ axis)]);
            s_lows[own]  = min(s_lows[own], ground + end.x);
            s_highs[own] = max(s_highs[own], knot.height + end.x);
            if (end.y > 0.0) fine = true;
        }
    }
    return uint(fine || (lies && ends));
}

/// Lays this cell: the surfaces over it that snow lies on, those on the tops of its corners first and then what is under them. Where there are too many, what is left out lies under another one, or is a scrap at the last corner.
uint layCell() {
    uint cell  = 0u;
    uint hung  = 0u;  // The knots that a surface hangs on already, a bit each, four tops and then what is under them.
    int  layer = 0;
    for (int next = 0; next < 8 && layer < SNOW_LAYERS; ++next) {
        const int      corner = next & 3;
        const int      which  = 1 + (next >> 2);
        const SnowKnot knot   = knotAt(corner, which);
        if (knot.height <= SNOW_NONE || knot.deep <= 0.0 || (hung >> next & 1u) != 0u) continue;
        const ivec4 on = surfaceOn(corner, which);
        cell |= hold(on) << snowFineAt(layer);
        for (int i = 0; i < 4; ++i) {
            if (on[i] == 0) continue;
            cell |= uint(on[i]) << (8 * layer + 2 * i);
            hung |= 1u << (4 * (on[i] - 1) + i);
        }
        ++layer;
    }
    return cell;
}

void main() {
    const int own   = int(gl_LocalInvocationIndex);
    const int block = snowBlockIndex(u_ring, ivec2(gl_WorkGroupID.xy));
    s_lows[own]  = -SNOW_NONE;
    s_highs[own] = SNOW_NONE;
    b_snowBlocks[block].cells[own] = snowCellDrawn(u_ring, ivec2(gl_GlobalInvocationID.xy)) ? layCell() : 0u;
    barrier();
    if (own > 0) return;
    float low  = -SNOW_NONE;
    float high = SNOW_NONE;
    for (int i = 0; i < CELLS; ++i) {
        low  = min(low, s_lows[i]);
        high = max(high, s_highs[i]);
    }
    b_snowBlocks[block].low  = low;
    b_snowBlocks[block].high = high;
}

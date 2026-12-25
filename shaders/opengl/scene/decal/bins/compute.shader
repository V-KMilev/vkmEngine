/** Bins the decals drawn into the cells of a grid over those in sight: one work group a decal sets its bit, and its word's summary bit, in every cell its box's world bounds reach, its invocations sharing the cells. The bits are ORed, so the cells do not depend on the order the groups run in. */

layout(local_size_x = GROUP_DECALS) in;

#define DECAL_CELLS_WRITE
#include "decals.glsl"

uniform int u_decalCount;  ///< The decals drawn.

void main() {
    const uint i = gl_WorkGroupID.x;
    if (i >= uint(u_decalCount)) return;

    // A gap lands on nothing.
    const Decal d = b_decals[i];
    if (d.landsOn == 0u) return;

    // The world bounds of its box: its middle, and half of each of its edges' reach along the axes.
    const mat3  toWorld = inverse(transpose(mat3(d.toBox[0].xyz, d.toBox[1].xyz, d.toBox[2].xyz)));
    const vec3  middle  = decalWorldOf(d, vec3(0.0));
    const vec3  reach   = 0.5 * (abs(toWorld[0]) + abs(toWorld[1]) + abs(toWorld[2]));
    const vec3  low     = decalGridAt(middle - reach);
    const vec3  high    = decalGridAt(middle + reach);
    // Out of sight: no fragment drawn lies in it.
    if (any(lessThan(high, vec3(0.0))) || any(greaterThan(low, vec3(u_decalCells)))) return;
    const uvec3 first = decalCellAt(low);
    const uvec3 cells = decalCellAt(high) - first + 1u;

    const uint word = i / 32u;
    const uint bit  = 1u << (i & 31u);
    const uint mark = 1u << (word & 31u);
    for (uint k = gl_LocalInvocationIndex; k < cells.x * cells.y * cells.z; k += gl_WorkGroupSize.x) {
        const uvec3 at   = first + uvec3(k % cells.x, (k / cells.x) % cells.y, k / (cells.x * cells.y));
        const uint  cell = decalCellIndex(at);
        atomicOr(b_decalCells[decalSummaryAt(cell, word / 32u)], mark);
        atomicOr(b_decalCells[decalWordAt(cell, word)], bit);
    }
}

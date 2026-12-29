/** Lists the surfaces of the deep snow that the eye may see (GLSnow::draw). One is cut finely where something trod, and where snow/cells says so, as at a rim, so that a print and a rim are round. A group looks at a block. */

#include "camera.glsl"
#define SNOW_BLOCKS_ACCESS readonly
#include "snow_cells.glsl"
#define SNOW_DRAWN_ACCESS
#include "snow_drawn.glsl"
#include "snow_rings.glsl"
#include "snow_tracks.glsl"

layout(local_size_x = SNOW_BLOCK, local_size_y = SNOW_BLOCK) in;

/// Whether the camera may see something in the box from @p low to @p high.
bool inView(vec3 low, vec3 high) {
    // Which sides of the picture each corner lies past.
    uint past = 31u;
    for (int i = 0; i < 8; ++i) {
        const vec4  clip = u_camera.viewProjection * vec4(mix(low, high, vec3(i & 1, (i >> 1) & 1, i >> 2)), 1.0);
        const uvec4 side = uvec4(lessThan(vec4(clip.x, -clip.x, clip.y, -clip.y), vec4(-clip.w)));
        past &= side.x | side.y << 1 | side.z << 2 | side.w << 3 | uint(clip.w <= 0.0) << 4;
    }
    return past == 0u;
}

/// At which edges of the cell from @p from to @p to something trod, a bit for each of SNOW_WAYS.
uint trodEdges(vec2 from, vec2 to) {
    uint edges = 0u;
    for (int way = 0; way < 4; ++way) {
        const vec2 on = vec2(SNOW_WAYS[way]);
        if (trodIn(mix(from, to, max(on, 0.0)), mix(to, from, max(-on, 0.0)))) edges |= 1u << way;
    }
    return edges;
}

void main() {
    const int   ring  = int(gl_WorkGroupID.z);
    const ivec2 block = ivec2(gl_WorkGroupID.xy);
    const ivec2 cell  = ivec2(gl_GlobalInvocationID.xy);
    const int   index = snowBlockIndex(ring, block);
    const uint  hangs = b_snowBlocks[index].cells[gl_LocalInvocationIndex];
    if (hangs == 0u) return;
    const vec2 low  = snowCornerPlace(ring, vec2(SNOW_BLOCK * block));
    const vec2 high = snowCornerPlace(ring, vec2(SNOW_BLOCK * (block + 1)));
    if (!inView(vec3(low.x, b_snowBlocks[index].low, low.y), vec3(high.x, b_snowBlocks[index].high, high.y))) return;

    const vec2 from = snowCornerPlace(ring, vec2(cell));
    const vec2 to   = snowCornerPlace(ring, vec2(cell + 1));
    const bool trod = ring < SNOW_TRACKS_RINGS && trodIn(from, to);
    const uint edges = trod ? trodEdges(from, to) : 0u;
    for (int layer = 0; layer < SNOW_LAYERS; ++layer) {
        const uint own = hangs >> (8 * layer) & 255u;
        if (own == 0u) break;
        const bool fine     = trod || (hangs >> snowFineAt(layer) & 1u) != 0u;
        const int  draw     = fine ? 1 : 0;
        const uint instance = atomicAdd(b_snowDraws[draw].instanceCount, 1u);
        b_snowSurfaces[snowSurfaceAt(int(instance), fine)] = snowListed(own, ring, cell, edges);
    }
}

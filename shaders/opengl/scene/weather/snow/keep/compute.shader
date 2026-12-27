/** Writes a tile into GLSnowGround's map, or empties one. */

#include "constants.glsl"
#define SNOW_GROUND_ACCESS writeonly
#include "snow_ground.glsl"
#include "snow_tile.glsl"

layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

uniform ivec2 u_first;    ///< The tile's first texel, from the world's zero.
uniform int   u_empties;  ///< 1 has nothing be there.

const int GAP = 2;  ///< Snow bridges a gap no more texels wide between two things that stand about as high, such as the slats of a table.

/// What a square of so many texels to each side of its middle does not fit on and is steeper all round than SNOW_STEEP, such as a post or a rail, carries no snow: that of what is under it runs on round it.
const int NARROW = 1;

const int STEEP_OVER = 2;  ///< How steep a place is, is the mean over so many texels to each side.

/// Snow is blown on over steps up to this high, and over this much more for each meter of its way, in meters.
const float CLIMBS = 0.35;
const float SLOPES = 0.60;

const int WAYS = 32;

struct Place { float top, low; };

/// Whether what is at @p at stands there down to the ground, with no air under it.
bool isSolid(ivec2 at) {
    const bvec2 stands = greaterThan(abs(texelFetch(u_covers, at, 0).rg), vec2(0.5));
    // A wall may end a little over the ground, where that is uneven. Under what is steep, as a board that leans on it, any air counts.
    return stands.y || (stands.x && texelFetch(u_tops, at, 0).g > 0.0);
}

/// The place under the height @p top at @p at, where @p ground lies under what covers it. What is solid is ground itself up to the level, and a wall over it.
Place placeOf(ivec2 at, float top, float ground) {
    if (!isSolid(at)) return Place(top, ground);
    return Place(top, top <= texelFetch(u_level, at, 0).r ? top : SNOW_NONE);
}

Place placeAt(ivec2 at) {
    return placeOf(at, texelFetch(u_tops, at, 0).r, texelFetch(u_ground, at, 0).r);
}

/// Heights round a group: as they are, with their gaps bridged, and of those the least round each, y where it may rise by SNOW_STEEP on the way there.
const int MARGIN = GAP + 2 * NARROW;
const int EDGE   = GROUP_IMAGE + 2 * MARGIN;
shared float s_heights[EDGE * EDGE];
shared float s_bridged[EDGE * EDGE];
shared vec2  s_leasts[EDGE * EDGE];

int edgeIndex(ivec2 at) {
    const ivec2 to = clamp(at, 0, EDGE - 1);
    return to.y * EDGE + to.x;
}

/// How high snow lies over a gap at @p at, between what stands on both sides of it on @p way, SNOW_NONE for no gap.
float bridgeOver(ivec2 at, ivec2 way) {
    float most = SNOW_NONE;
    for (int back = 1; back <= GAP; ++back) {
        for (int on = 1; back + on <= GAP + 1; ++on) {
            const float first  = s_heights[edgeIndex(at - back * way)];
            const float second = s_heights[edgeIndex(at + on * way)];
            if (abs(first - second) <= SNOW_SAME + SNOW_HOLDS * SNOW_TEXEL * float(back + on)) most = max(most, min(first, second));
        }
    }
    return most;
}

/// How high the top at @p at of a group carries snow, or the ground @p under it, with its gaps bridged: as high as it is, or, where it is narrow, as what the square of NARROW fits on there.
float carriedAt(ivec2 at, bool under) {
    const ivec2 first = GROUP_IMAGE * ivec2(gl_WorkGroupID.xy) + SNOW_BLOWN - MARGIN;
    const int   own   = int(gl_LocalInvocationIndex);
    const int   group = GROUP_IMAGE * GROUP_IMAGE;
    for (int i = own; i < EDGE * EDGE; i += group) {
        const Place there = placeAt(first + ivec2(i % EDGE, i / EDGE));
        // What leans on a wall is no narrower for it.
        s_heights[i] = under && there.low > SNOW_NONE ? there.low : there.top;
    }
    barrier();
    for (int i = own; i < EDGE * EDGE; i += group) {
        const ivec2 here = ivec2(i % EDGE, i / EDGE);
        s_bridged[i] = max(s_heights[i], max(bridgeOver(here, ivec2(1, 0)), bridgeOver(here, ivec2(0, 1))));
    }
    barrier();
    for (int i = own; i < EDGE * EDGE; i += group) {
        vec2 least = vec2(-SNOW_NONE);
        for (int y = -NARROW; y <= NARROW; ++y) {
            for (int x = -NARROW; x <= NARROW; ++x) {
                const float rises = SNOW_STEEP * SNOW_TEXEL * length(vec2(x, y));
                least = min(least, s_bridged[edgeIndex(ivec2(i % EDGE, i / EDGE) + ivec2(x, y))] + vec2(0.0, rises));
            }
        }
        s_leasts[i] = least;
    }
    barrier();
    vec2 most = vec2(SNOW_NONE);  // How high the square fits on it, y or on what is no steeper than snow stands.
    for (int y = -NARROW; y <= NARROW; ++y) {
        for (int x = -NARROW; x <= NARROW; ++x) most = max(most, s_leasts[edgeIndex(MARGIN + at + ivec2(x, y))]);
    }
    const float whole = s_bridged[edgeIndex(MARGIN + at)];
    return whole - most.y > SNOW_SAME ? most.x : whole;
}

/// The share of its snow that the surface of height @p height in @p seen holds at @p at, by how steep it is there and round it: a stone or a step is steep in parts alone.
float holdsAt(sampler2D seen, ivec2 at, float height) {
    float sum = 0.0;
    float all = 0.0;
    for (int y = -STEEP_OVER; y <= STEEP_OVER; ++y) {
        for (int x = -STEEP_OVER; x <= STEEP_OVER; ++x) {
            const vec2 there = texelFetch(seen, at + ivec2(x, y), 0).rg;
            if (abs(there.x - height) > SNOW_SAME + SNOW_STEEP * SNOW_TEXEL * length(vec2(x, y))) continue;
            sum += there.y;
            all += 1.0;
        }
    }
    return all > 0.0 ? sum / all : 1.0;
}

/// The share of the snow of the open that is blown in to the ground of height @p low at @p at: the more, the nearer the open is and the more of what lies round. No wall lets any through.
float blownIn(ivec2 at, float low) {
    float sum = 0.0;
    for (int way = 0; way < WAYS; ++way) {
        const float turn   = 2.0 * PI * (float(way) + 0.5) / float(WAYS);
        const vec2  onward = vec2(cos(turn), sin(turn));
        for (int off = 1; off <= SNOW_BLOWN; ++off) {
            const Place there = placeAt(at + ivec2(round(float(off) * onward)));
            if (there.low <= SNOW_NONE || abs(there.low - low) > CLIMBS + SLOPES * SNOW_TEXEL * float(off)) break;
            if (there.top - there.low < SNOW_SAME) {
                const float far = float(off - 1) / float(SNOW_BLOWN);
                sum += 1.0 - far * far;
                break;
            }
        }
    }
    // At the edge of a wide cover the open is half of what lies round.
    return min(2.0 * sum / float(WAYS), 1.0);
}

void main() {
    const ivec2 own = ivec2(gl_GlobalInvocationID.xy);
    const int   to  = snowGroundIndex(u_first + own);
    if (u_empties != 0) {
        b_snowGround[to] = SnowGround(SNOW_NONE, SNOW_NONE, 0u);
        return;
    }
    const ivec2 at    = own + SNOW_BLOWN;
    const ivec2 local = ivec2(gl_LocalInvocationID.xy);
    const Place seen  = placeAt(at);
    Place here = placeOf(at, carriedAt(local, false), carriedAt(local, true));
    const bool isGone = here.top < seen.top - SNOW_SAME;
    if (isGone) {
        // What is too narrow is not there, and covers nothing.
        if (here.low > SNOW_NONE && here.top <= texelFetch(u_level, at, 0).r) here.top = here.low;
    } else if (seen.low == seen.top && here.top - seen.top < SNOW_SAME) {
        here.low = here.top;
    }

    const bool isCovered = here.low > SNOW_NONE && here.top - here.low >= SNOW_SAME;
    // A steep cover holds none at all, and is no stone that is steep in parts alone.
    const float holds = isCovered && !isGone && texelFetch(u_tops, at, 0).g <= 0.0 ? 0.0 : holdsAt(u_tops, at, here.top);
    const float blown = here.low <= SNOW_NONE ? 0.0 : isCovered ? blownIn(at, here.low) : 1.0;
    const vec4 shares = vec4(holds, holdsAt(u_ground, at, here.low), blown, 0.0);
    b_snowGround[to] = SnowGround(here.top, here.low, packUnorm4x8(shares));
}

/** Ties the snow's surface to the corners of a ring (snow/heights): what each joins beside it, how it is rounded, and where it ends. At its border the ring is as high as the next one, which is worked out before it. */

#include "constants.glsl"
#define SNOW_GROUND_ACCESS readonly
#include "snow_ground.glsl"
#include "snow_corners.glsl"
#define SNOW_KNOTS_ACCESS
#include "snow_knots.glsl"

layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

uniform int u_ring;

/// Snow runs on over a step of so many meters, and of so many more for each meter that it runs, besides what it buries.
const float BRIDGES    = 0.03;
const float BRIDGES_ON = 0.25;

const float DOWN_WALLS = 3.0;  ///< Snow that slides down over a bare wall comes to stand lower by so many times the height of that.

const float COVERS = 0.25;  ///< What stands more than this over a surface covers it, and is no step in what it lies on, in meters.
const float PAST   = 0.15;  ///< What lies so much lower than where a drop begins is past its edge, in meters.
const float BORDER = 8.0;   ///< Over so many cells a ring takes on the heights of the next.

const int   BLUR     = 2;    ///< An edge is blurred over so many texels to each side, so that it runs straight across them.
const float ONE_SIDE = 0.3;  ///< How far the ground round an end has to lie to one side, in texels, so that its edge faces the other.

ivec2 g_corner = ivec2(0);

/// The corners of a group and those round it, a row after the other, the tops of all and then what is under them: as the snow fell on them, and as it lies.
const int ROUND = 2;
const int EDGE  = GROUP_IMAGE + 2 * ROUND;
shared SnowCorner s_fell[2 * EDGE * EDGE];
shared SnowCorner s_lies[2 * EDGE * EDGE];

int edgeIndex(ivec2 at, int which) {
    return ((which - 1) * EDGE + at.y) * EDGE + at.x;
}

SnowCorner cornerAt(ivec2 to, int which) {
    return s_lies[edgeIndex(ivec2(gl_LocalInvocationID.xy) + ROUND + to, which)];
}

SnowGround groundPast(ivec2 texels) {
    return b_snowGround[snowGroundIndex(snowFirst(u_ring) + g_corner * (1 << u_ring) + texels)];
}

/// The snow at @p at of a group's corners once what stood too steep beside it has slid onto it: the less, the higher a bare wall between the two is, so that little comes down from a table. Where the ground rises on the way, the snow leans on it and stays as high as it was. Where none comes to lie, the slope beside it goes on under the ground.
SnowCorner withSlides(ivec2 at, int which) {
    SnowCorner own = s_fell[edgeIndex(at, which)];
    if (own.height <= SNOW_NONE) return own;
    const float ground = groundOf(own);
    const float least  = max(own.height, ground);
    // Under a cover lies what is blown in there and no more: a wall may stand between that place and the snow beside it.
    const bool  takes  = which == SNOW_ON_TOP || own.deep > 0.0;
    float most = own.height;
    for (int i = 0; i < 9 && takes; ++i) {
        const ivec2 to    = ivec2(i % 3, i / 3) - 1;
        const float falls = SNOW_STEEP * snowCellSize(u_ring) * length(vec2(to));
        for (int other = SNOW_ON_TOP; other <= SNOW_UNDER_TOP; ++other) {
            const SnowCorner there = s_fell[edgeIndex(clamp(at + to, 0, EDGE - 1), other)];
            if (there.deep <= 0.0) continue;
            const float rises = max(ground - groundOf(there), 0.0);
            const float wall  = max(groundOf(there) - least, 0.0);
            most = max(most, there.height - max(falls - rises, 0.0) - DOWN_WALLS * wall);
        }
    }
    own.deep   = most > ground ? most - ground : min(most - ground, -SNOW_SINK);
    own.height = ground + own.deep;
    return own;
}

/// A step of the ground no larger than this, over @p apart meters, is none.
float evenStep(float apart) {
    return BRIDGES + BRIDGES_ON * apart;
}

/// How large a step of the ground between @p a and @p b, @p apart meters from each other, snow runs on over: what the lower of the two surfaces buries, and some more.
float buries(SnowCorner a, SnowCorner b, float apart) {
    return evenStep(apart) + max(min(a.height, b.height) - min(groundOf(a), groundOf(b)), 0.0);
}

/// Whether @p bare holds no snow and stands over the surface of @p snow beside it.
bool wallsIn(SnowCorner bare, SnowCorner snow) {
    return bare.deep <= 0.0 && groundOf(bare) > snow.height + BRIDGES;
}

/// Whether snow may run on from @p a to @p b, @p way from it on X and Z, in meters: the ground goes on as steep as it is at either, or the step in it is buried and the snow itself stands no steeper than it can.
bool runsOn(SnowCorner a, SnowCorner b, vec2 way) {
    if (a.height <= SNOW_NONE || b.height <= SNOW_NONE || wallsIn(a, b) || wallsIn(b, a)) return false;
    const float apart   = length(way);
    const vec2  climbs  = vec2(dot(a.climbs, way), dot(b.climbs, way));
    const vec2  ground  = abs(groundOf(b) - groundOf(a) - climbs);
    const vec2  surface = abs(b.height - a.height - climbs);
    const float step    = min(ground.x, ground.y);
    return step <= evenStep(apart) || (step <= buries(a, b, apart) && min(surface.x, surface.y) <= BRIDGES + SNOW_STEEP * apart);
}

/// Which surface of the corner @p to the surface @p which of the corner @p from may run on to, the nearest in height, 0 for none.
int nearestAt(ivec2 from, int which, ivec2 to) {
    const SnowCorner own = cornerAt(from, which);
    int   best  = 0;
    float least = 0.0;
    for (int other = SNOW_ON_TOP; other <= SNOW_UNDER_TOP; ++other) {
        const SnowCorner there = cornerAt(to, other);
        if (!runsOn(own, there, snowCellSize(u_ring) * vec2(to - from))) continue;
        const float off = abs(groundOf(there) - groundOf(own));
        if (best != 0 && off >= least) continue;
        best  = other;
        least = off;
    }
    return best;
}

/// Whether the ground between this corner and the next on @p way follows the line from @p a to @p b, but for what is buried. A wall between them does not.
bool followsLine(SnowCorner a, SnowCorner b, ivec2 way) {
    const int   cell = 1 << u_ring;
    const float step = buries(a, b, snowCellSize(u_ring));
    for (int next = 1; next < cell; ++next) {
        const SnowGround there = groundPast(next * way);
        const float line = mix(groundOf(a), groundOf(b), float(next) / float(cell));
        if (min(abs(there.top - line), abs(there.low - line)) > step) return false;
    }
    return true;
}

/// The knot that the surface @p which of this corner joins on @p way, 0 for none. That one says the same of this.
int joinedOn(int which, ivec2 way) {
    const int other = nearestAt(ivec2(0), which, way);
    if (other == 0 || nearestAt(way, other, ivec2(0)) != which) return 0;
    return followsLine(cornerAt(ivec2(0), which), cornerAt(way, other), way) ? other : 0;
}

/// How high the ground stands @p texels from this corner, as who comes from the height @p base meets it: on the top there, or on what lies under that.
float standsAt(ivec2 texels, float base) {
    const SnowGround there = groundPast(texels);
    const float over  = there.top - base;
    const bool  under = there.low > SNOW_NONE && (over > COVERS || abs(there.low - base) < abs(over));
    return under ? there.low : there.top;
}

/// Of the ground round the place @p texels from this corner, x the share that stands over @p least, as who comes from the height @p base meets it, and yz the way to that on X and Z.
vec3 standsRound(ivec2 texels, float base, float least) {
    vec3  sum = vec3(0.0);
    float all = 0.0;
    for (int y = -BLUR; y <= BLUR; ++y) {
        for (int x = -BLUR; x <= BLUR; ++x) {
            const float weight = float((BLUR + 1 - abs(x)) * (BLUR + 1 - abs(y)));
            if (standsAt(texels + ivec2(x, y), base) > least) sum += weight * vec3(1.0, x, y);
            all += weight;
        }
    }
    return sum / all;
}

/// Where the surface @p own ends on @p way, at the first step of the ground that its snow does not bury, or else at the largest: x how much higher the ground is there, in meters, y how far off it is, in cells. At a drop that is the edge of what it lies on, over which @p outward leads, and at a wall, less than 0, some way into it.
vec2 endOn(SnowCorner own, ivec2 way, out vec2 outward) {
    outward = vec2(way);
    const int   cell  = 1 << u_ring;
    const float whole = evenStep(SNOW_TEXEL) + max(own.deep, 0.0);
    float base   = groundOf(own);
    float before = base;
    float after  = base;
    int   at     = cell;
    for (int next = 1; next <= cell && abs(after - before) <= whole; ++next) {
        const float stands = standsAt(next * way, base);
        if (abs(stands - base) > abs(after - before)) {
            before = base;
            after  = stands;
            at     = next;
        }
        base = stands;
    }
    if (after >= before) return vec2(before - groundOf(own), -float(at) / float(cell));
    const float least = before - min(PAST, 0.5 * (before - after));
    const vec3  here  = standsRound((at - 1) * way, before, least);
    const vec3  past  = standsRound(at * way, before, least);
    const vec2  back  = here.yz + past.yz;
    if (length(back) > ONE_SIDE) outward = -normalize(back);
    const float off = float(at - 1) + clamp((here.x - 0.5) / max(here.x - past.x, 1e-3), 0.01, 1.0);
    return vec2(before - SNOW_SINK - groundOf(own), off / float(cell));
}

/// Rounds @p knot, the surface @p which of this corner, by what it runs on to round it.
void roundOff(inout SnowKnot knot, int which) {
    const SnowCorner own = cornerAt(ivec2(0), which);
    float mean  = 0.0;
    vec2  climb = vec2(0.0);
    vec2  all   = vec2(0.0);
    for (int i = 0; i < 9; ++i) {
        const ivec2 to = ivec2(i % 3, i / 3) - 1;
        if (to == ivec2(0)) continue;
        const bool beside = to.x == 0 || to.y == 0;
        const int  way    = to.x > 0 ? 0 : to.y > 0 ? 1 : to.x < 0 ? 2 : 3;
        const int  other  = beside ? int(knot.joins >> (2 * way)) & 3 : nearestAt(ivec2(0), which, to);
        if (other == 0) continue;
        const float over   = cornerAt(to, other).height - own.height;
        const vec2  weight = vec2(2 - abs(to));
        mean  += weight.x * weight.y / 16.0 * over;
        climb += vec2(to) * weight.yx * over;
        all   += vec2(abs(to)) * weight.yx;
    }
    // Where none lies it stays under the ground, and elsewhere over it.
    const float rounds = own.deep > 0.0 ? max(mean, -0.5 * own.deep) : 0.0;
    climb /= snowCellSize(u_ring) * max(all, vec2(1.0));
    knot.height = own.height + rounds;
    knot.deep   = own.deep + rounds;
    knot.face   = packSnorm2x16(normalize(vec3(-climb.x, 1.0, -climb.y)).xz);
}

/// Has @p knot know the edges that it @p ends at, over each of which @p outwards leads: how near the nearest is, and the way out over those that are near.
void findRim(inout SnowKnot knot, vec2 ends[4], vec2 outwards[4]) {
    vec3 sum = vec3(0.0);
    for (int way = 0; way < 4; ++way) {
        if (ends[way].y <= 0.0) continue;
        const float off = ends[way].y * snowCellSize(u_ring);
        knot.inside = min(knot.inside, off);
        knot.edges |= snowTurn(outwards[way]) << (8 * way);
        sum        += max(SNOW_RIM - off, 0.0) * vec3(outwards[way], 1.0);
    }
    knot.outward = packSnorm2x16(sum.xy / max(sum.z, 1e-4));
}

/// Brings @p knot, the surface @p own rounded, to the next ring's surface as it nears the border.
void bringToNext(inout SnowKnot knot, SnowCorner own) {
    const ivec2 off   = abs(g_corner - SNOW_CELLS / 2);
    const float share = 1.0 - (float(SNOW_CELLS / 2) - float(max(off.x, off.y))) / BORDER;
    if (share <= 0.0 || u_ring + 1 == SNOW_RINGS) return;
    const vec2  at    = vec2(snowFirst(u_ring) + g_corner * (1 << u_ring) - snowFirst(u_ring + 1)) / float(2 << u_ring);
    const ivec2 first = ivec2(floor(at));
    vec4  sum = vec4(0.0);  // Its height, its depth and its face,
    float all = 0.0;        // by this weight.
    for (int i = 0; i < 4; ++i) {
        const vec2  to     = vec2(first + snowCornerOf(i)) - at;
        const float weight = (1.0 - abs(to.x)) * (1.0 - abs(to.y));
        if (weight <= 0.0) continue;
        const vec2 way = snowCellSize(u_ring + 1) * to;
        for (int which = SNOW_ON_TOP; which <= SNOW_UNDER_TOP; ++which) {
            const SnowKnot there = b_snowKnots[snowKnotIndex(u_ring + 1, first + snowCornerOf(i), which)];
            if (!runsOn(own, SnowCorner(there.height, there.deep, own.climbs), way)) continue;
            sum += weight * vec4(there.height, there.deep, unpackSnorm2x16(there.face));
            all += weight;
            break;
        }
    }
    if (all <= 0.0) return;
    const vec4 mixed = mix(vec4(knot.height, knot.deep, unpackSnorm2x16(knot.face)), sum / all, share);
    knot.height = mixed.x;
    knot.deep   = mixed.y;
    knot.face   = packSnorm2x16(mixed.zw);
}

SnowKnot knotOf(int which) {
    const SnowCorner own = cornerAt(ivec2(0), which);
    SnowKnot knot = SnowKnot(own.height, own.deep, SNOW_RIM, 0u, 0u, 0u, uint[](0u, 0u, 0u, 0u), 0u);
    if (own.height <= SNOW_NONE) return knot;
    vec2 ends[4];
    vec2 outwards[4];
    for (int way = 0; way < 4; ++way) {
        const int other = joinedOn(which, SNOW_WAYS[way]);
        ends[way]      = other != 0 ? vec2(0.0) : endOn(own, SNOW_WAYS[way], outwards[way]);
        knot.ends[way] = packHalf2x16(ends[way]);
        knot.joins    |= uint(other) << (2 * way);
    }
    roundOff(knot, which);
    findRim(knot, ends, outwards);
    bringToNext(knot, own);
    return knot;
}

void main() {
    const ivec2 first = GROUP_IMAGE * ivec2(gl_WorkGroupID.xy) - ROUND;
    const int   own   = int(gl_LocalInvocationIndex);
    const int   group = GROUP_IMAGE * GROUP_IMAGE;
    for (int i = own; i < 2 * EDGE * EDGE; i += group) {
        const ivec2 at = ivec2(i % EDGE, i / EDGE % EDGE);
        s_fell[i] = snowCorner(u_ring, min(first + at, ivec2(SNOW_CELLS + ROUND)), i >= EDGE * EDGE);
    }
    barrier();
    for (int i = own; i < EDGE * EDGE; i += group) {
        const ivec2 at = ivec2(i % EDGE, i / EDGE);
        s_lies[i]               = withSlides(at, SNOW_ON_TOP);
        s_lies[EDGE * EDGE + i] = withSlides(at, SNOW_UNDER_TOP);
        dropBuried(s_lies[i], s_lies[EDGE * EDGE + i]);
    }
    barrier();
    g_corner = ivec2(gl_GlobalInvocationID.xy);
    if (max(g_corner.x, g_corner.y) > SNOW_CELLS) return;
    for (int which = SNOW_ON_TOP; which <= SNOW_UNDER_TOP; ++which) b_snowKnots[snowKnotIndex(u_ring, g_corner, which)] = knotOf(which);
}

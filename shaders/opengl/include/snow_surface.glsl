/** The snow that lies deep round the eye as a surface of its own (GLSnow::draw), which the prepass and the forward pass place alike, so that their depths agree (GLDepth::EYE_TEST_EQUAL). Needs camera.glsl first. */

#include "constants.glsl"
#define SNOW_KNOTS_ACCESS readonly
#include "snow_knots.glsl"
#define SNOW_DRAWN_ACCESS readonly
#include "snow_drawn.glsl"
#include "snow_tracks.glsl"

uniform int   u_snow;       ///< 1 for a draw of the snow, 0 for one of a mesh.
uniform float u_snowShows;  ///< How far the snow has faded in over what is painted under it, 0 to 1.

bool onSnow() { return u_snow != 0; }

/// How a draw of the snow fades (fade.glsl).
uint snowFade() {
    const uint step = uint(u_snowShows * float(INSTANCE_FADE_STEPS));
    return step < INSTANCE_FADE_STEPS ? INSTANCE_FADES_IN | step << INSTANCE_OBJECT_BITS : 0u;
}

/// From how far off the eye on a track turns from a shape into shading alone, until where the last ring that shows them may end, in meters.
const float TRACKS_FADE_TO   = SNOW_TEXEL * float((SNOW_CELLS / 2 - 2) << (SNOW_TRACKS_RINGS - 1));
const float TRACKS_FADE_FROM = 0.8 * TRACKS_FADE_TO;

const ivec2 SNOW_CORNER[6] = ivec2[](ivec2(0, 0), ivec2(0, 1), ivec2(1, 1), ivec2(0, 0), ivec2(1, 1), ivec2(1, 0));

/// Has the vertex go by the cell that @p drawn names.
void readCell(uint drawn) {
    g_hangs = snowHangsOf(drawn);
    for (int i = 0; i < 4; ++i) {
        const int layer = int(g_hangs >> (2 * i) & 3u);
        if (layer != 0) g_knots[i] = b_snowKnots[snowKnotIndex(snowRingOf(drawn), snowCellOf(drawn) + snowCornerOf(i), layer)];
    }
}

bool hangsOn(int corner) { return (g_hangs >> (2 * corner) & 3u) != 0u; }

/// The corners at the ends of a cell's edge on each of SNOW_WAYS.
const ivec2 EDGES[4] = ivec2[](ivec2(1, 3), ivec2(2, 3), ivec2(0, 2), ivec2(0, 1));

/// The point @p s of the way from @p a to @p b.
Spot between(Spot a, Spot b, float s) {
    return Spot(mix(a.at, b.at, s), mix(a.faces, b.faces, s), mix(a.inside, b.inside, s));
}

/// The snow on the knot @p i of the cell.
Spot spotOf(int i) {
    const SnowKnot knot = g_knots[i];
    return Spot(
        vec4(vec2(snowCornerOf(i)), knot.height - knot.deep, knot.deep),
        vec4(unpackSnorm2x16(knot.face), unpackSnorm2x16(knot.outward)),
        knot.inside
    );
}

/// The point @p s of the way from the corner @p from, where the surface hangs, to the corner @p to beside it, where it does not: out to the edge of what it lies on, or on into a wall, as steep as it comes there.
Spot endingAt(int from, int to, float s, float size) {
    const int   way  = snowWayTo(from, to);
    const vec2  on   = vec2(SNOW_WAYS[way]);
    const vec2  end  = unpackHalf2x16(g_knots[from].ends[way]);
    const float gone = min(s / ENDS_BY, 1.0);
    Spot spot = spotOf(from);
    spot.at.xyz += gone * vec3(abs(end.y) * on, end.x);
    if (end.y <= 0.0) {
        const vec2  face   = spot.faces.xy;
        const float climbs = -dot(face, on) / sqrt(max(1.0 - dot(face, face), 1e-4));
        if (spot.at.w > 0.0) spot.at.w = max(spot.at.w + gone * (climbs * abs(end.y) * size - end.x), 0.0);
        return spot;
    }
    spot.faces.zw = snowEdgeFaces(g_knots[from], way);
    spot.inside   = min((1.0 - gone) * end.y * size, spot.inside);
    return spot;
}

/// Places the vertex of a draw of the snow, on a surface that faces @p N. False where its cell has none to draw.
bool snowPlace(out vec4 place, out vec3 N) {
    place = vec4(0.0);
    N     = vec3(0.0, 1.0, 0.0);
    const int   cellAt  = gl_VertexID / SNOW_CELL_CORNERS;
    const int   corner  = gl_VertexID % SNOW_CELL_CORNERS;
    const int   blockAt = cellAt / (SNOW_BLOCK * SNOW_BLOCK);
    const int   within  = cellAt % (SNOW_BLOCK * SNOW_BLOCK);
    const int   blocks  = SNOW_CELLS / SNOW_BLOCK;
    const ivec2 cell    = SNOW_BLOCK * ivec2(blockAt % blocks, blockAt / blocks) + ivec2(within % SNOW_BLOCK, within / SNOW_BLOCK);
    const ivec2 inner   = cell - u_snowInner;
    if (min(inner.x, inner.y) >= 0 && max(inner.x, inner.y) < SNOW_CELLS / 2) return false;

    vec4  around[4];
    float low  = -SNOW_NONE;
    float high = SNOW_NONE;
    for (int i = 0; i < 4; ++i) {
        around[i] = snowAt(cell + ivec2(i & 1, i >> 1));
        high = max(high, around[i].x);
        low  = min(low, around[i].y > SNOW_NONE ? around[i].y : around[i].x);
    }
    const float edge  = SNOW_TEXEL * float(1 << (u_snowRing - 1));
    const float step  = SNOW_STEP + SNOW_STEEP * edge;
    const bool  upper = corner >= 6;
    if (low <= SNOW_NONE || (upper && high - low <= step)) return false;

    // One surface under all four corners, with snow at one of them at least.
    const float level = upper ? high : low;
    float deep = 0.0;
    vec2  surfaces[4];
    for (int i = 0; i < 4; ++i) {
        surfaces[i] = snowNear(around[i], level, step);
        if (surfaces[i].x <= SNOW_NONE) return false;
        deep = max(deep, surfaces[i].y);
    }
    if (deep <= 0.0) return false;

    const ivec2 at     = SNOW_CORNER[corner % 6];
    const ivec2 here   = cell + at;
    const vec2  own    = surfaces[at.x + 2 * at.y];
    const vec2  ground = SNOW_TEXEL * (vec2(u_snowFirst + (here << (u_snowRing - 1))) + 0.5);
    float height = own.x;
    N = snowRounds(here, height, edge, step);
    // Where it ends it stays in the ground.
    place = vec4(ground.x, own.y > 0.0 ? height : own.x, ground.y, 1.0);
    return true;
}

/// Whether the surface hangs on all corners of its cell, and is torn nowhere.
bool isWhole() {
    return hangsOn(0) && hangsOn(1) && hangsOn(2) && hangsOn(3) && !isTorn(0, 1) && !isTorn(2, 3) && !isTorn(0, 2) && !isTorn(1, 3);
}

/// The point at @p f of a cell, 0 to 1 along X and Z: between the points on its four edges (a Coons patch).
Spot spotWithin(vec2 f, float size) {
    const bvec2 low  = lessThan(f, vec2(1.0));
    const bvec2 high = greaterThan(f, vec2(0.0));
    Spot corner0;
    Spot corner1;
    Spot corner2;
    Spot corner3;
    if (low.x && low.y)   corner0 = spotAtCorner(0, size);
    if (high.x && low.y)  corner1 = spotAtCorner(1, size);
    if (low.x && high.y)  corner2 = spotAtCorner(2, size);
    if (high.x && high.y) corner3 = spotAtCorner(3, size);
    // On an edge it is what that edge says.
    const bool inner = low.x && low.y && high.x && high.y;
    Spot alongLow;
    Spot alongHigh;
    Spot besideLow;
    Spot besideHigh;
    if (inner && isWhole()) return between(between(corner0, corner1, f.x), between(corner2, corner3, f.x), f.y);
    if (inner || !high.y) alongLow   = spotOnEdge(0, 1, f.x, corner0, corner1, size);
    if (!high.y) return alongLow;
    if (inner || !low.y)  alongHigh  = spotOnEdge(2, 3, f.x, corner2, corner3, size);
    if (!low.y) return alongHigh;
    if (inner || !high.x) besideLow  = spotOnEdge(0, 2, f.y, corner0, corner2, size);
    if (!high.x) return besideLow;
    if (inner || !low.x)  besideHigh = spotOnEdge(1, 3, f.y, corner1, corner3, size);
    if (!low.x) return besideHigh;
    const Spot corners = between(between(corner0, corner1, f.x), between(corner2, corner3, f.x), f.y);
    const Spot along   = between(alongLow, alongHigh, f.y);
    const Spot beside  = between(besideLow, besideHigh, f.x);
    return Spot(
        along.at + beside.at - corners.at,
        along.faces + beside.faces - corners.faces,
        along.inside + beside.inside - corners.inside
    );
}

/// Whether the surface runs from the corner @p from, where it hangs, into a wall on the way to the corner @p to.
bool endsInWall(int from, int to) {
    return unpackHalf2x16(g_knots[from].ends[snowWayTo(from, to)]).y < 0.0;
}

/// Where the point @p s of the cell's edge on SNOW_WAYS[@p way] is drawn, so that both cells there draw the same: at an end of the edge where it is straight, and at a point of the next ring's where it is that ring's @p border too.
float pointOnEdge(int way, float s, uint trod, bool border) {
    const int  a = EDGES[way].x;
    const int  b = EDGES[way].y;
    const bool isTrod = (trod >> way & 1u) != 0u;
    if (hangsOn(a) && hangsOn(b)) {
        if (isTorn(a, b)) return s;
        const bool isStraight = (g_knots[a].deep > 0.0) == (g_knots[b].deep > 0.0) && min(g_knots[a].inside, g_knots[b].inside) >= SNOW_RIM;
        if (!isTrod && isStraight) return step(0.5, s);
    } else if (!isTrod && s > 0.0 && s < 1.0) {
        // In a wall the edge ends before the corner, which each of the two cells may have elsewhere.
        if (hangsOn(a) && endsInWall(a, b)) return s < 0.5 ? 0.0 : ENDS_BY;
        if (hangsOn(b) && endsInWall(b, a)) return s > 0.5 ? 1.0 : 1.0 - ENDS_BY;
    }
    const float points = 0.5 * float(SNOW_FINE);
    return border ? floor(points * s + 0.5) / points : s;
}

/// Gives the @p spot at @p place its rim: a quarter of a circle, seen from the side, out to the edge.
SnowPoint withRim(Spot spot, vec2 place) {
    const float inside = min(spot.inside / SNOW_RIM, 1.0);
    const float rises  = sqrt(max(inside * (2.0 - inside), 0.0));
    const float whole  = spot.at.w;
    const float deep   = whole > 0.0 ? rises * whole : max(whole, -SNOW_SINK);
    const vec2  face    = spot.faces.xy;
    const vec3  faces   = vec3(face.x, sqrt(max(1.0 - dot(face, face), 0.0)), face.y);
    const vec3  outward = vec3(spot.faces.z, 0.0, spot.faces.w);
    // The last part has it face up where the others are nothing.
    const vec3  N = rises * SNOW_RIM * faces + (1.0 - inside) * max(whole, 0.0) * outward + vec3(0.0, 1e-5, 0.0);
    return SnowPoint(vec3(place.x, spot.at.z + deep, place.y), normalize(N), deep);
}

/// Places the vertex of a draw of the snow.
SnowPoint snowPlace() {
    // The vertices of a cell drawn whole come first, then those of one cut finely.
    const bool  fine  = gl_VertexID >= 4;
    const int   at    = fine ? gl_VertexID - 4 : gl_VertexID;
    const int   parts = fine ? SNOW_FINE : 1;
    const uint  drawn = b_snowSurfaces[snowSurfaceAt(gl_InstanceID, fine)];
    const ivec2 cell  = snowCellOf(drawn);
    const int   ring  = snowRingOf(drawn);
    readCell(drawn);
    vec2 f = vec2(at % (parts + 1), at / (parts + 1)) / float(parts);
    if (fine) {
        const uint trod = snowTrodOf(drawn);
        const int  last = ring + 1 < SNOW_RINGS ? SNOW_CELLS - 1 : -1;
        if (f.x >= 1.0) f.y = pointOnEdge(0, f.y, trod, cell.x == last);
        if (f.x <= 0.0) f.y = pointOnEdge(2, f.y, trod, last > 0 && cell.x == 0);
        if (f.y >= 1.0) f.x = pointOnEdge(1, f.x, trod, cell.y == last);
        if (f.y <= 0.0) f.x = pointOnEdge(3, f.x, trod, last > 0 && cell.y == 0);
    }
    const Spot spot  = spotWithin(f, snowCellSize(ring));
    const vec2 place = snowCornerPlace(ring, vec2(cell) + spot.at.xy);
    SnowPoint point = withRim(spot, place);
    if (fine && point.deep > 0.0 && ring < SNOW_TRACKS_RINGS) {
        const vec2  off   = abs(place - u_camera.cameraPosition.xz);
        const float shows = 1.0 - smoothstep(TRACKS_FADE_FROM, TRACKS_FADE_TO, max(off.x, off.y));
        if (shows > 0.0) point.place.y -= shows * tracksSink(point.deep) * pressedAt(point.place, point.deep).x;
    }
    return point;
}

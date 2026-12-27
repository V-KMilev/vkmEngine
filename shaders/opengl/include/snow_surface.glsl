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

/// By this share of the way to the next corner a surface that ends there has come to its edge. The rest of the way is that edge.
const float ENDS_BY = float(SNOW_FINE - 1) / float(SNOW_FINE);

/// A point of a surface of the snow.
struct SnowPoint {
    vec3  place;
    vec3  N;
    float deep;  ///< How deep the snow is under it, in meters.
};

/// What a point is mixed from. Its rim follows from that once it is mixed.
struct Spot {
    vec4  at;      ///< Where it is on X and Z, in cells from its cell's first corner, how high the ground is there, and how deep the snow on it, in meters.
    vec4  faces;   ///< X and Z of the way it faces, but for its rim, and of its outward.
    float inside;  ///< How far inside of an edge it is, in meters.
};

/// The knots of a cell that a surface hangs on, and at which corners, two bits a corner (snow_cells.glsl).
SnowKnot g_knots[4];
uint     g_hangs;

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

/// Whether the surface is torn between two corners that it hangs on, @p a and @p b beside it: it hangs together over the others.
bool isTorn(int a, int b) {
    return (g_knots[a].joins >> (2 * snowWayTo(a, b)) & 3u) == 0u;
}

/// Where the surface has the corner @p i of its cell: on its knot, or where it ends on the way there.
Spot spotAtCorner(int i, float size) {
    if (hangsOn(i)) return spotOf(i);
    const int  x      = i ^ 1;
    const int  z      = i ^ 2;
    const int  across = i ^ 3;
    const bool onX    = hangsOn(x);
    const bool onZ    = hangsOn(z);
    const bool alone  = !onX && !onZ;  // It hangs on the corner across alone.
    Spot fromX;
    Spot fromZ;
    if (onX) fromX = endingAt(x, i, 1.0, size);
    if (onZ) fromZ = endingAt(z, i, 1.0, size);
    if (alone) {
        fromX = endingAt(across, x, 1.0, size);
        fromZ = endingAt(across, z, 1.0, size);
    }
    if (!onX && !alone) return fromZ;
    if (!onZ && !alone) return fromX;
    Spot spot = between(fromX, fromZ, 0.5);
    if (alone) {
        // Its own corner is round. A square one would come out behind a thin wall that stands turned.
        const vec2 corner = vec2(snowCornerOf(across));
        spot.at.xy = corner + sqrt(0.5) * (fromX.at.xy + fromZ.at.xy - 2.0 * corner);
    }
    return spot;
}

/// How far from the corner @p from the surface ends on the way to the corner @p to, in cells.
float endsAt(int from, int to) {
    return abs(unpackHalf2x16(g_knots[from].ends[snowWayTo(from, to)]).y);
}

/// The point @p s of the way from the corner @p a, which the surface has at @p first, to the corner @p b beside it, which it has at @p last. What lies on the edge between two cells depends on the edge alone, so that no gap opens there. Where the surface is torn it goes out to where its upper part ends, down there, and on along the lower one.
Spot spotOnEdge(int a, int b, float s, Spot first, Spot last, float size) {
    if (s <= 0.0) return first;
    if (s >= 1.0) return last;
    const bool torn = hangsOn(a) && hangsOn(b) && isTorn(a, b);
    if (hangsOn(a) == hangsOn(b) && !torn) return between(first, last, s);
    const bool fromA = hangsOn(a) && (!torn || g_knots[a].height >= g_knots[b].height);
    const bool below = torn && (fromA ? s : 1.0 - s) >= ENDS_BY;
    float onA = s;
    float onB = 1.0 - s;
    if (below) {
        const float endA = endsAt(a, b);
        const float endB = endsAt(b, a);
        if (fromA) onB = ENDS_BY * min((1.0 - endA) / max(endB, 1e-3), 1.0);
        else       onA = ENDS_BY * min((1.0 - endB) / max(endA, 1e-3), 1.0);
    }
    Spot spotA;
    Spot spotB;
    if (fromA || below)  spotA = endingAt(a, b, onA, size);
    if (!fromA || below) spotB = endingAt(b, a, onB, size);
    if (!below) return fromA ? spotA : spotB;
    const vec2 at = fromA ? spotA.at.xy : spotB.at.xy;
    Spot lower = fromA ? spotB : spotA;
    lower.at.xy = at;
    return lower;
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

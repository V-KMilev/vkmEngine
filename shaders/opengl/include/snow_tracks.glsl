/** The tracks in the deep snow (GLSnowTracks). */

#include "bspline.glsl"
#include "ground_noise.glsl"

layout(binding = WEATHER_SLOT_TRACKS)    uniform sampler2D u_tracks;    ///< How full of snow the tracks were as each place was pressed, and how far that was, in TRACKS_LASTS. It wraps.
layout(binding = WEATHER_SLOT_TRACKS_AT) uniform sampler2D u_tracksAt;  ///< How high the foot of what pressed it stood, in meters: over a place there may be snow twice, as on an awning.
uniform float u_tracksFilled;  ///< How often snow has filled them so far.
uniform ivec2 u_tracksFrom;    ///< The first texel of the map's window, from the world's zero.

const float TRACKS_PACKED = 0.12;  ///< The share of its depth that snow keeps under a foot.
const float TRACKS_UNDER  = 0.30;  ///< What stands in the snow reaches so far under the ground at the most, in meters.

/// How far the edge of a track strays, in meters, and how many times on a meter, as loose snow breaks off it.
const float TRACKS_STRAYS   = 0.03;
const float TRACKS_CRUMBLES = 11.0;

/// How far past the texels that were pressed a track may show, in texels: as the curve through them goes, and as it strays.
const int TRACKS_REACH = 3;

/// How far snow @p deep sinks where it is pressed down whole, in meters.
float tracksSink(float deep) {
    return (1.0 - TRACKS_PACKED) * deep;
}

/// What four texels of the map still show, once what has been filled since is gone.
vec4 tracksLeft(vec2 between) {
    return clamp(textureGather(u_tracks, between / float(TRACKS_RES)) * float(TRACKS_LASTS) - u_tracksFilled, 0.0, 1.0);
}

/// 1 for each of the same four texels whose track is in the snow that lies @p deep meters at @p height, and 0 for one in the snow over or under that.
vec4 tracksIn(vec2 between, float height, float deep) {
    const vec4 off = abs(textureGather(u_tracksAt, between / float(TRACKS_RES)) - height);
    return vec4(lessThan(off, vec4(deep + TRACKS_UNDER)));
}

/// How far the snow at @p place, which lies @p deep meters, is pressed down: x 0 where it lies as it fell to 1 for down to the ground, yz how much that grows on a meter along X and Z. Smooth, as a cubic B-spline of the map.
vec3 pressedAt(vec3 place, float deep) {
    const vec2 strays = TRACKS_STRAYS * (vec2(groundNoise(TRACKS_CRUMBLES * place.xz, 11), groundNoise(TRACKS_CRUMBLES * place.xz, 12)) - 0.5);
    const vec2 grid = (place.xz + strays) / TRACKS_TEXEL - 0.5;
    const vec2 from = grid - vec2(u_tracksFrom);
    if (min(from.x, from.y) < 1.0 || max(from.x, from.y) > float(TRACKS_RES - 3)) return vec3(0.0);
    const vec2 cell = floor(grid);
    vec4 a = tracksLeft(cell);
    vec4 b = tracksLeft(cell + vec2(2.0, 0.0));
    vec4 c = tracksLeft(cell + vec2(0.0, 2.0));
    vec4 d = tracksLeft(cell + 2.0);
    if (a + b + c + d == vec4(0.0)) return vec3(0.0);
    a *= tracksIn(cell, place.y, deep);
    b *= tracksIn(cell + vec2(2.0, 0.0), place.y, deep);
    c *= tracksIn(cell + vec2(0.0, 2.0), place.y, deep);
    d *= tracksIn(cell + 2.0, place.y, deep);
    vec2 w0, w1, w2, w3;
    vec2 d0, d1, d2, d3;
    bsplineWeights(grid - cell, w0, w1, w2, w3);
    bsplineSlopes(grid - cell, d0, d1, d2, d3);
    const vec4 wx = vec4(w0.x, w1.x, w2.x, w3.x);
    const vec4 wy = vec4(w0.y, w1.y, w2.y, w3.y);
    const vec4 dx = vec4(d0.x, d1.x, d2.x, d3.x);
    const vec4 dy = vec4(d0.y, d1.y, d2.y, d3.y);
    // A row a column of these: a gather gives (0, 1), (1, 1), (1, 0), (0, 0).
    const mat4 rows = mat4(vec4(a.wz, b.wz), vec4(a.xy, b.xy), vec4(c.wz, d.wz), vec4(c.xy, d.xy));
    const vec4 along = wx * rows;
    return vec3(dot(along, wy), vec2(dot(dx * rows, wy), dot(along, dy)) / TRACKS_TEXEL);
}

/// Whether something trod between @p from and @p to, on X and Z, or so near that its track reaches in.
bool trodIn(vec2 from, vec2 to) {
    const ivec2 first = max(ivec2(floor(from / TRACKS_TEXEL)) - TRACKS_REACH, u_tracksFrom);
    const ivec2 last  = min(ivec2(ceil(to / TRACKS_TEXEL)) + TRACKS_REACH, u_tracksFrom + TRACKS_RES);
    for (int y = first.y + 1; y < last.y; y += 2) {
        for (int x = first.x + 1; x < last.x; x += 2) {
            if (tracksLeft(vec2(x, y)) != vec4(0.0)) return true;
        }
    }
    return false;
}

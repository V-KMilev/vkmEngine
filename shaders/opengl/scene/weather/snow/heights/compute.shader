/** How high snow stands round the eye at each corner of a ring of GLSnow's cells. It lies as deep on everything as it fell, less where the ground is steep, drops away or is covered, and more in a hollow. None lies on water. A place holds the same snow in every ring. */

#include "camera.glsl"
#include "ground_noise.glsl"
#define SNOW_GROUND_ACCESS readonly
#include "snow_ground.glsl"
#include "snow_corners.glsl"
#include "../../level_waters.glsl"

layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

layout(binding = 0, rgba32f) uniform writeonly image2DArray u_corners;  ///< What snowCorner() reads.

uniform int   u_ring;
uniform ivec2 u_first;  ///< The ring's first corner, its margin among them, in texels of the ground from the world's zero.
uniform float u_deep;   ///< How deep it lies on open ground, on average, in meters.

/// How large its drifts are, wide and narrow: how many lie on a meter, and how far they change its depth.
const vec2 DRIFTS       = vec2(0.17, 0.60);
const vec2 DRIFTS_DEPTH = vec2(0.80, 0.35);

/// What stands this much higher or lower than a place is no part of the ground there, in meters; so much more for each meter that it lies deep; and for each meter that it is off.
const float STEP       = 0.20;
const float STEP_DEEP  = 0.30;
const float STEP_CLIMB = 0.50;

/// How much of its depth it loses where all round is a drop, and where all round are walls.
const float LOSES_AT_DROPS = 1.0;
const float LOSES_AT_WALLS = 0.5;

/// How far it fills a hollow, and how far it leaves a hump, as shares of its depth.
const float FILLS  = 0.8;
const float LEAVES = 2.0;

const float BANK = 1.0;  ///< How steep it slopes down to a water.

/// The edge of what is blown in under a cover is ragged by this share of it, so many times on a meter.
const float RAGGED       = 0.30;
const float RAGGED_HEAPS = 3.0;

/// How far round a place the ground is looked at, in meters, where the snow is a meter deep and where it is thin.
const vec3 LOOKS_THIN = vec3(0.10, 0.20, 0.40);
const vec3 LOOKS_DEEP = vec3(0.15, 0.45, 0.90);

/// Half of the ways to look; the others lead back from them.
const int  WAYS      = 4;
const vec2 WAY[WAYS] = vec2[](vec2(1.0, 0.0), vec2(0.7071, 0.7071), vec2(0.0, 1.0), vec2(-0.7071, 0.7071));

/// How deep it may lie at @p place on ground of height @p base for the waters there, whose edge it slopes down to, in meters.
float leftByWater(vec2 place, float base) {
    float most = u_deep * 2.0;
    for (int i = 0; i < u_waterCount; ++i) {
        const LevelWater water = b_waters[i];
        if (base >= water.level.x) continue;
        most = min(most, BANK * length(max(max(water.area.xy - place, place - water.area.zw), 0.0)));
    }
    return most;
}

/// How much higher than @p base the ground at @p place stands, on the top there or @p under it: more than @p step for a wall, less than its opposite for a drop.
float groundOver(vec2 place, float base, float step, bool under) {
    const SnowGround there = b_snowGround[snowGroundIndex(snowGroundTexel(place))];
    if (under && there.low <= SNOW_NONE) return 2.0 * step;
    return (under ? there.low : there.top) - base;
}

/// The snow on ground of height @p base at @p place, which @p holds this share by its own steepness: on the top there, or on what is @p under it. x how deep it lies, in meters, yz how steep the ground goes on along X and Z.
vec3 liesOn(vec2 place, float base, float holds, bool under) {
    const vec3 looks = mix(LOOKS_THIN, LOOKS_DEEP, u_deep);
    float falls  = 0.0;
    float walls  = 0.0;
    float hollow = 0.0;
    vec2  climbs = vec2(0.0);
    vec2  across = vec2(0.0);
    for (int look = 0; look < 3; ++look) {
        const float step = STEP + STEP_DEEP * u_deep + STEP_CLIMB * looks[look];
        for (int i = 0; i < WAYS; ++i) {
            const vec2 on    = looks[look] * WAY[i];
            const vec2 overs = vec2(groundOver(place + on, base, step, under), groundOver(place - on, base, step, under));
            const bvec2 goes = lessThan(abs(overs), vec2(step));
            walls  += dot(vec2(greaterThanEqual(overs, vec2(step))), vec2(1.0));
            falls  += dot(vec2(lessThanEqual(overs, vec2(-step))), vec2(1.0));
            climbs += dot(vec2(goes) * vec2(1.0, -1.0), overs) / looks[look] * WAY[i];
            across += dot(vec2(goes), vec2(1.0)) * WAY[i] * WAY[i];
            if (all(goes)) hollow += clamp(0.5 * (overs.x + overs.y), -LEAVES * u_deep, FILLS * u_deep);
        }
    }
    climbs /= max(across, vec2(1.0));
    falls  /= float(6 * WAYS);
    walls  /= float(6 * WAYS);
    hollow /= float(3 * WAYS);

    const vec2  drifts = vec2(groundNoise(DRIFTS.x * place, 21), groundNoise(DRIFTS.y * place, 22)) - 0.5;
    const float share  = sqrt(max(1.0 - LOSES_AT_DROPS * falls - LOSES_AT_WALLS * walls, 0.0));
    const float deep   = share * min(holds, snowHeldAt(length(climbs))) * (u_deep * (1.0 + dot(drifts, DRIFTS_DEPTH)) + hollow);
    return vec3(clamp(deep, 0.0, leftByWater(place, base)), climbs);
}

/// The corner at @p place, as liesOn() has it but for the @p share of its snow that comes there. Past where none comes that is less than 0, so that the line where the snow ends is not bound to the corners.
SnowCorner cornerOn(vec2 place, float base, float holds, float share, bool under) {
    const vec3  lies = liesOn(place, base, holds, under);
    const float deep = share * lies.x;
    return SnowCorner(base + deep, deep, lies.yz);
}

void store(ivec2 at, SnowCorner corner, bool under) {
    imageStore(u_corners, ivec3(at, snowLayer(u_ring, under)), vec4(corner.height, corner.deep, corner.climbs));
}

void main() {
    const ivec2 at    = ivec2(gl_GlobalInvocationID.xy);
    const ivec2 texel = u_first + at * (1 << u_ring);
    const vec2  place = SNOW_TEXEL * (vec2(texel) + 0.5);
    const vec2  away  = abs(place - u_camera.cameraPosition.xz);
    const float reach = SNOW_TEXEL * float((SNOW_CELLS / 2) << (SNOW_RINGS - 1));
    const float nears = 1.0 - smoothstep(0.75, 0.95, max(away.x, away.y) / reach);

    const SnowGround ground = b_snowGround[snowGroundIndex(texel)];
    const vec3       shares = snowShares(ground);
    SnowCorner top = SnowCorner(SNOW_NONE, 0.0, vec2(0.0));
    SnowCorner low = top;
    if (ground.top > SNOW_NONE) top = cornerOn(place, ground.top, shares.x, nears, false);
    if (ground.low > SNOW_NONE && ground.low < ground.top) {
        const float ends = SNOW_THINS + RAGGED * groundNoise(RAGGED_HEAPS * place, 23);
        low = cornerOn(place, ground.low, shares.y, nears * (shares.z - ends) / (1.0 - ends), true);
        dropBuried(top, low);
    }
    store(at, top, false);
    store(at, low, true);
}

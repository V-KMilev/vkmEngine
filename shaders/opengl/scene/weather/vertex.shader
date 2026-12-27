/** The rain and the snow round the eye without attributes: each instance a streak as long as a blink of a film camera sees a drop or a flake fall. Its place follows from its number and the time alone, wrapped in a box round the eye, so it stands in the world as the eye moves. Half of it is driven by the wind, and the other half falls steeper, in the eddies among houses and trees. Far off, an instance is a card with many streaks on it. A splash is the crown that a drop throws up from what it lands on, and a drip a drop that lets go of the edge of a roof. Each is lit and fogged where it is. */

#include "camera.glsl"
#include "color.glsl"
#include "constants.glsl"
#include "fog.glsl"
#include "wind.glsl"
#include "cluster_grid.glsl"
#include "shadows.glsl"
#include "ambient.glsl"
#include "open_sky.glsl"
#include "flash.glsl"
#include "ground_noise.glsl"
#include "level_waters.glsl"

uniform int   u_kind;      ///< WEATHER_DROPS or WEATHER_FLAKES in the air, WEATHER_SPLASHES off the ground, or WEATHER_DRIPS off the roofs.
uniform float u_box;       ///< The box's edge, in meters.
uniform vec3  u_center;    ///< Its middle.
uniform mat4  u_blown;     ///< How far the wind has carried each size, less where the middle is, in boxes: along X and along Z for the driven stream, then for the one in the eddies.
uniform vec4  u_fallen;    ///< How far each size has come along Y, in the same way.
uniform vec4  u_falls;     ///< How fast each size falls, in m/s.
uniform vec4  u_winds;     ///< How far each stream is carried along X and Z while it sinks a meter, in meters: xy the driven one, zw the one in the eddies.
uniform float u_blink;     ///< How long the film is open for one picture, in seconds.
uniform float u_width;     ///< Of the largest drop or flake, of the crown it throws up, or of a card, in meters.
uniform float u_thick;     ///< Of the largest streak on a card, in meters.
uniform float u_long;      ///< Of a card, in meters.
uniform float u_strength;  ///< The opacity of one that is at least a pixel wide.
uniform float u_clock;     ///< In lives of a splash for the splashes, in turns of a flake's swaying for the flakes, in seconds for the drips.

#include "shelter.glsl"

out vec2      vAt;      ///< x across the streak, y along it: -1 to 1.
out vec4      vColor;   ///< Its light, and how much of what is behind it is hidden, where it is whole.
flat out vec4 vCard;    ///< Of a card: x its number, y how long a streak is on it and z how thick, in meters, w how wide a pixel is there. x is -1 for anything else.
out vec3      vPlace;   ///< Where on the card, in the world.
flat out int  vStream;  ///< The card's: DRIVEN or IN_EDDIES.
flat out vec3 vCrown;   ///< Of a splash: x its age, 0 to 1, y a number of its own, z how wide a pixel is on it, in halves of its width. x is -1 for anything else.

/// From where on a card is drawn, in meters; it is whole at twice that.
const float CARD_BEGINS = 6.0;

/// How far a flake sways to a side as it sinks, in meters.
const float SWAYS = 0.09;

/// Rain comes in clumps and sheets, whose edge is this long, in meters.
const float CLUMP = 1.7;
const float SHEET = 11.0;

/// How wide a drop right before the eye is blurred, in meters, and how far off it is sharp.
const float BLUR  = 0.012;
const float SHARP = 2.5;

/// How much of what falls is in the eddies.
const float EDDYING = 0.5;

/// How far a gust thickens what falls, and a lull thins it, as a share of how far it speeds the wind.
const float GUST_THICKENS = 0.8;

/// A roof's edge is looked for this far to each side, in meters, and counts from this high over what lies under it.
const float EAVE_WITHIN = 0.45;
const float EAVE_HIGH   = 1.0;

/// Over waves higher than this a crown would hang in the air, in meters.
const float HIGH_WAVES = 0.1;

/// What covers less than this of what is behind it is not seen, so it is not lit either.
const float FAINTEST = 0.02;

const float DRIP_CROWN  = 0.15;  ///< How long the crown of a drip is seen, in seconds.
const float CROWN_WHITE = 0.65;  ///< How much of the light on it a crown sends on: half of it is clear water.

struct Streak {
    vec3  head;
    vec3  along;   ///< From the head back to where it was a blink ago.
    float width;   ///< In meters.
    float shown;   ///< 0 for one that is not drawn.
    int   stream;  ///< DRIVEN or IN_EDDIES.
    vec2  crown;   ///< The x and y of vCrown.
};

const vec2   NO_CROWN = vec2(-1.0, 0.0);
const Streak NONE     = Streak(vec3(0.0), vec3(0.0), 0.0, 0.0, DRIVEN, NO_CROWN);
const vec3   UPRIGHT  = vec3(0.0, 1e-3, 0.0);  ///< The along of a crown.

/// How much brighter a drop or a flake is than what stands round it, on average: it gathers the light of half the sky.
const float GATHERS = 1.6;

/// The light that a drop or a flake at @p p shows the eye. A drop shows what stands round it, turned upside down, and the lamps that shine through it. A flake is lit from above and scatters a lamp's light all round.
vec3 fallingLight(vec3 p) {
    const bool  flake  = u_kind == WEATHER_FLAKES;
    const vec3  onward = -toViewer(p);
    const float depth  = max(viewDepthOf(p), u_camera.zNear);
    const int   ci     = clusterIndex(screenUvOf(p), depth, u_camera.zNear, u_camera.zFar);
    vec3 light = GATHERS * environmentIrradiance(clusterProbes(ci), volumeLightAt(p, vec3(0.0)), p, flake ? vec3(0.0, 1.0, 0.0) : normalize(vec3(onward.x, 0.6, onward.z)));
    if (u_weather.flash.w > 0.0) light += flashAlong(onward, 1.0);
    // A card is lit at its corners alone, so a lamp right beside one would light up all of it.
    const float size = max(u_long, 0.05);
    for (int i = nextLight(ci, 0); i < u_lights.lightCount; i = nextLight(ci, i + 1)) {
        const Light lamp = u_lights.lights[i];
        vec3  L;
        const float atten = punctualAttenuation(lamp, int(lamp.position.w), p, size, L);
        if (atten <= 0.0) continue;
        const float ahead = max(dot(onward, L), 0.0);
        const float phase = flake ? 0.4 + 0.6 * ahead * ahead : 0.25 + 3.0 * ahead * ahead * ahead * ahead * ahead * ahead;
        light += lamp.color.xyz * (lamp.color.w * atten * pointShadow(lamp, p) * phase / PI);
    }
    return light;
}

/// Which of its four sizes drop or flake @p n is of, 0 for the smallest. The harder it rains, the larger drops there are (Marshall and Palmer 1948).
int sizeOf(int n) {
    const float largest = u_kind == WEATHER_FLAKES ? 1.0 : sqrt(u_weather.rain.x);
    return min(int(4.0 * largest * noiseHash(ivec3(n, 61, 67))), 3);
}

/// How thick one of @p size is, as a share of the largest.
float thickOf(int size) {
    return 0.25 * float(size + 1);
}

int streamOf(int n) {
    return noiseHash(ivec3(n, 47, 53)) < EDDYING ? IN_EDDIES : DRIVEN;
}

/// Which way @p size falls in @p stream, and how fast, in m/s.
vec3 velocityOf(int size, int stream) {
    const vec2 slant = stream == DRIVEN ? u_winds.xy : u_winds.zw;
    return u_falls[size] * vec3(slant.x, -1.0, slant.y);
}

/// How high that stands which a drop lands on at @p p's place on the ground: the map from above knows no water.
float landingAt(vec3 p) {
    float top = topAt(p);
    for (int i = 0; i < u_waterCount; ++i) {
        const LevelWater water = b_waters[i];
        if (water.level.x - water.level.y > HIGH_WAVES) continue;
        if (all(greaterThan(p.xz, water.area.xy)) && all(lessThan(p.xz, water.area.zw))) top = max(top, water.level.y);
    }
    return top;
}

/// Drop or flake @p n in the air, or a card of them.
Streak falling(int n) {
    const vec3 own    = noiseHash3(ivec3(n, 7, 11));
    const vec3 chance = noiseHash3(ivec3(n, 19, 29));
    const int  size   = sizeOf(n);
    const int  stream = streamOf(n);
    const vec2 blown  = vec2(u_blown[2 * stream][size], u_blown[2 * stream + 1][size]);
    const vec3 velocity = velocityOf(size, stream);
    vec3  head  = u_center + u_box * (fract(own + vec3(blown.x, u_fallen[size], blown.y)) - 0.5);
    vec3  along = -u_blink * velocity;
    float width = u_long > 0.0 ? u_width : u_width * thickOf(size);
    float shown = max(1.0 + GUST_THICKENS * (gustAt(head.xz) - 1.0), 0.0);
    if (u_long > 0.0) {
        along = -u_long * normalize(velocity);
        head -= 0.5 * along;
    } else if (u_kind == WEATHER_DROPS) {
        // No two fall quite alike in air that is never still.
        along  = along * mix(0.6, 1.3, chance.y) + 0.10 * length(along) * vec3(chance.z - 0.5, 0.0, chance.y - 0.5);
        // Of its own place in the box, so a clump falls and drifts with its drops.
        const vec2  among = u_box * vec2(own.x + 0.6 * own.z, own.y);
        const float thick = 0.5 * groundNoise(among / CLUMP, 60) + 0.5 * groundNoise(among / SHEET, 61);
        shown *= mix(0.3, 1.0, chance.z) * smoothstep(0.2, 0.75, thick) * 1.6;
    } else {
        // Whole turns of the clock, so that none jumps as it begins anew.
        const vec2 turns = 1.0 + floor(3.0 * noiseHash3(ivec3(n, 13, 17)).xy);
        const vec2 at    = 2.0 * PI * (turns * u_clock + own.yx);
        head.xz  += SWAYS * sin(at);
        const vec2 aside = SWAYS * 2.0 * PI * turns / FLAKE_SWAY_SECONDS * cos(at);
        along -= u_blink * vec3(aside.x, 0.0, aside.y);
    }
    // A card asks at each of its corners.
    if (u_long <= 0.0) shown *= comesTo(head, stream);
    const vec3 off = abs(head - u_center) / (0.5 * u_box);
    return Streak(head, along, width, shown * (1.0 - smoothstep(0.7, 1.0, max(off.x, max(off.y, off.z)))), stream, NO_CROWN);
}

/// The crown @p n off the ground, which with each of its lives stands elsewhere.
Streak standingCrown(int n) {
    const float lives = u_clock + noiseHash(ivec3(n, 3, 5));
    const int   life  = int(floor(lives));
    const vec3  own   = noiseHash3(ivec3(n, life, 17));
    const vec2  where = fract(own.xy + vec2(u_blown[0].x, u_blown[1].x)) - 0.5;
    const float age   = fract(lives);
    vec3 head = u_center + u_box * vec3(where.x, 0.0, where.y);
    if (openSkyKnows(head) <= 0.0) return NONE;
    head.y = landingAt(head);
    const float comes = comesTo(head + vec3(0.0, LEE_ENDS, 0.0), streamOf(n));
    const float large = thickOf(sizeOf(n)) * mix(0.5, 1.0, sqrt(age));
    const float rim   = 2.0 * max(abs(where.x), abs(where.y));
    return Streak(head, UPRIGHT, u_width * large, comes * (1.0 - smoothstep(0.6, 1.0, rim)) * (1.0 - age * age), DRIVEN, vec2(age, own.z));
}

/// Drip @p n, which falls from the edge of a roof again and again, and ends in a crown.
Streak dripping(int n) {
    const vec2 own   = noiseHash3(ivec3(n, 23, 37)).xy;
    const vec2 where = fract(own + vec2(u_blown[0].x, u_blown[1].x)) - 0.5;
    vec3 at = u_center + u_box * vec3(where.x, 0.0, where.y);
    if (openSkyKnows(at) <= 0.0) return NONE;

    // Toward the highest side, up to the last place that is still outside.
    const float under = landingAt(at);
    float lip  = under;
    vec3  side = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        const float way = float(i & 2) - 1.0;
        const vec3  to  = (i & 1) == 0 ? vec3(way, 0.0, 0.0) : vec3(0.0, 0.0, way);
        const float top = topAt(at + EAVE_WITHIN * to);
        if (top <= lip) continue;
        lip  = top;
        side = to;
    }
    if (under < -1e5 || lip < under + EAVE_HIGH) return NONE;
    for (int i = 1; i <= 3; ++i) {
        const vec3  next = at + EAVE_WITHIN / 3.0 * side;
        const float top  = topAt(next);
        if (top > under + EAVE_HIGH) {
            lip = top;
            break;
        }
        at = next;
    }

    const float lands = sqrt(2.0 * (lip - under) / GRAVITY);
    const vec3  often = noiseHash3(ivec3(n, 41, 43));
    const float turn  = lands + mix(0.05, 0.9, often.x);
    const float since = fract(u_clock / turn + often.y) * turn;
    const float rim   = 1.0 - smoothstep(0.6, 1.0, 2.0 * max(abs(where.x), abs(where.y)));
    if (since < lands) {
        const vec3 head = vec3(at.x, lip - 0.5 * GRAVITY * since * since, at.z);
        return Streak(head, vec3(0.0, max(u_blink * GRAVITY * since, u_width), 0.0), u_width, rim, DRIVEN, NO_CROWN);
    }
    const float age = (since - lands) / DRIP_CROWN;
    if (age >= 1.0) return NONE;
    return Streak(vec3(at.x, under, at.z), UPRIGHT, 9.0 * u_width, 0.6 * rim * (1.0 - age * age), DRIVEN, vec2(age, often.z));
}

Streak streakOf(int n) {
    if (u_kind == WEATHER_SPLASHES) return standingCrown(n);
    if (u_kind == WEATHER_DRIPS)    return dripping(n);
    return falling(n);
}

/// Whether a streak at @p middle, @p reach long, may lie in the picture.
bool inPicture(vec3 middle, float reach) {
    const vec4  clip = u_camera.viewProjection * vec4(middle, 1.0);
    const float rim  = clip.w + reach * max(u_camera.projection[0][0], u_camera.projection[1][1]);
    return all(lessThanEqual(abs(clip.xy), vec2(rim)));
}

void main() {
    const Streak streak = streakOf(gl_InstanceID);
    const bool   card   = u_long > 0.0;
    const bool   crown  = streak.crown.x >= 0.0;
    const vec3   middle = streak.head + 0.5 * streak.along;
    const float  depth  = viewDepthOf(middle);
    // One right before the eye would cross the whole picture, and a card's streaks would lie in one plane.
    const float  shown  = streak.shown * (card ? smoothstep(CARD_BEGINS, 2.0 * CARD_BEGINS, depth) : smoothstep(0.25, 0.9, depth));

    vAt         = vec2(0.0);
    vColor      = vec4(0.0);
    vCard       = vec4(-1.0, 0.0, 0.0, 0.0);
    vCrown      = vec3(streak.crown, 0.0);
    vPlace      = vec3(0.0);
    vStream     = DRIVEN;
    gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
    if (shown <= 0.0 || !inPicture(middle, length(streak.along) + streak.width)) return;

    // Never thinner than a pixel, or it breaks into dots; a far one fades instead.
    const float pixel  = pixelAt(depth);
    const float blur   = card || crown ? 0.0 : BLUR * max(1.0 / depth - 1.0 / SHARP, 0.0);
    const float width  = max(streak.width + blur, 1.4 * pixel);
    const float covers = min(u_strength * shown, 1.0) * min(streak.width / width, 1.0);
    if (covers < FAINTEST) return;

    const vec3  onward = normalize(streak.along);
    const vec3  across = cross(toViewer(middle), onward);
    const vec3  beside = across / max(length(across), 1e-6);

    vAt = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2.0 - 1.0;
    // A crown stands on its foot, as high as it is wide.
    const vec3 corner = crown
        ? middle + 0.5 * width * (beside * vAt.x + onward * (vAt.y + 1.0))
        : middle + 0.5 * ((card ? 0.0 : width) * onward * vAt.y + width * beside * vAt.x + streak.along * vAt.y);
    const vec3  lit   = card ? corner : middle;
    const vec2  uv    = screenUvOf(lit);
    const vec4  fog   = fogAt(uv, viewDepthOf(lit), 0.0);
    const vec3  light = fallingLight(lit) * (crown ? CROWN_WHITE : 1.0) * fog.a + fog.rgb;
    // It hides no more of the glow that a lamp has in the air than it makes up for, or it would be a dark speck before the lamp.
    const float glow = luma(localFogAt(uv, FOG_REACH).rgb);
    vColor = covers * vec4(light, min(luma(light) / max(glow, 1e-6), 1.0));
    if (card) {
        const int size = sizeOf(gl_InstanceID);
        vCard   = vec4(float(gl_InstanceID), u_blink * length(velocityOf(size, streak.stream)), u_thick * thickOf(size), pixel);
        vPlace  = corner;
        vStream = streak.stream;
    }
    vCrown.z    = 2.0 * pixel / width;
    gl_Position = u_camera.viewProjection * vec4(corner, 1.0);
}

/** A streak of rain, soft across and toward its ends, the crown of a drop that landed, or a round, soft flake of snow: covering what is behind it by its opacity, the reflection inputs too. */

#include "tiling_noise.glsl"
#include "camera.glsl"
#include "shadows.glsl"

uniform int u_kind;  ///< As in the vertex shader.

#include "shelter.glsl"

uniform float u_long;    ///< Of a card, in meters.
uniform float u_width;
uniform float u_filled;  ///< The share of the places in its middle that hold a streak.

in vec2      vAt;      ///< x across the streak, y along it: -1 to 1.
in vec4      vColor;   ///< Its light, and how much of what is behind it is hidden, where it is whole.
flat in vec4 vCard;    ///< Of a card: x its number, y how long a streak is on it and z how thick, in meters, w how wide a pixel is there. x is -1 for anything else.
in vec3      vPlace;   ///< Where on the card, in the world.
flat in int  vStream;  ///< The card's: DRIVEN or IN_EDDIES.
flat in vec3 vCrown;   ///< Of a splash: x its age, 0 to 1, y a number of its own, z how wide a pixel is on it, in halves of its width. x is -1 for anything else.

layout(location = OUT_COLOR)          out vec4 FragColor;
layout(location = OUT_REFLECT_WEIGHT) out vec4 ReflectWeight;
layout(location = OUT_REFLECT_ENV)    out vec4 ReflectEnv;

/// How thick a droplet of a crown is, in halves of the crown's width, and for how much of its life the film is open.
const float DROPLET = 0.06;
const float BLINKS  = 0.15;

/// Where droplet @p own of a crown is at @p age, from the crown's foot, in halves of its width.
vec2 leapAt(vec2 own, float age) {
    return vec2((own.x * 2.0 - 1.0) * age * 0.9, (0.5 + own.y) * 5.0 * age * (1.0 - age));
}

/// The crown of a splash: a low heap of white water, and droplets that leap out of it, each a streak as long as a blink sees it fly.
float crownAt(vec2 at) {
    const float age = vCrown.x;
    const vec2  p   = vec2(at.x, at.y + 1.0);
    float white = 0.5 * (1.0 - age) * smoothstep(1.0, 0.0, 1.5 * abs(p.x) + 1.4 * p.y);
    // A droplet finer than a pixel is drawn a pixel wide and fainter, or it glitters.
    const float wide  = length(vec2(DROPLET, 0.7 * vCrown.z));
    const float faint = DROPLET / wide;
    for (int i = 0; i < 6; ++i) {
        const vec2  own   = noiseHash3(ivec3(int(vCrown.y * 65535.0), i, 31)).xy;
        const vec2  to    = leapAt(own, age);
        const vec2  back  = leapAt(own, max(age - BLINKS, 0.0)) - to;
        const float along = clamp(dot(p - to, back) / max(dot(back, back), 1e-6), 0.0, 1.0);
        white += faint * smoothstep(1.0, 0.0, length(p - to - along * back) / wide);
    }
    return min(white, 1.0);
}

/// How wide the place of one streak is on a card, how many of its lengths lie from one to the next, and how much less or more that is from column to column.
const float CARD_PLACE  = 0.09;
const float CARD_APART  = 1.6;
const vec2  CARD_VARIES = vec2(0.75, 1.35);

/// The streaks of a card at @p at, each somewhere in a place of its own. Toward the edge more places are empty, so that no outline shows.
float cardAt(vec2 at) {
    const vec2  size   = vec2(u_width, u_long);
    const vec2  here   = (0.5 * at + 0.5) * size;
    const int   column = int(here.x / CARD_PLACE);
    const vec2  way    = noiseHash3(ivec3(int(vCard.x), column, 71)).xy;
    const vec2  place  = vec2(CARD_PLACE, max(CARD_APART * vCard.y, CARD_PLACE) * mix(CARD_VARIES.x, CARD_VARIES.y, way.y));
    const vec2  places = here / place + vec2(0.0, way.x);
    const vec3  own    = noiseHash3(ivec3(int(vCard.x), column, 72 + int(places.y)));
    const vec2  middle = 2.0 * (here + (0.5 - fract(places)) * place) / size - 1.0;
    const vec2  rim    = max(1.0 - middle * middle * middle * middle, 0.0);
    const float filled = u_filled * rim.x * rim.y;
    if (own.z >= filled) return 0.0;
    const float drawn  = max(vCard.z, 1.4 * vCard.w);
    const vec2  reach  = 0.5 * vec2(drawn, max(vCard.y * mix(0.6, 1.0, own.y), drawn));
    const vec2  off    = (fract(places) * place - mix(reach, place - reach, own.xy)) / reach;
    const vec2  within = max(1.0 - off * off, 0.0);
    if (min(within.x, within.y) <= 0.0) return 0.0;
    // A card is wide enough to stand half under a roof, so each of its streaks asks for itself.
    return within.x * within.y * within.y * mix(0.3, 1.0, own.z / filled) * min(vCard.z / drawn, 1.0) * comesTo(vPlace, vStream);
}

float shapeAt(vec2 at) {
    if (vCard.x >= 0.0) return cardAt(at);
    if (vCrown.x >= 0.0) return crownAt(at);
    const vec2 off = at * at;
    if (u_kind == WEATHER_FLAKES) return smoothstep(1.0, 0.0, off.x + off.y);
    const float along = 1.0 - off.y;
    return (1.0 - off.x) * along * along;
}

void main() {
    const float covers = vAlpha * shapeAt(vAt);
    const vec4  fog    = fragmentFog();
    FragColor     = vec4((vColor * fog.a + fog.rgb) * covers, covers);
    ReflectWeight = vec4(0.0, 0.0, 0.0, covers);
    ReflectEnv    = vec4(0.0, 0.0, 0.0, covers);
}

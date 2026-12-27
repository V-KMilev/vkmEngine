/** Presses what moves into the deep snow: its lowest point over each texel is the one that stays, as the depth test keeps the greatest. */
#include "snow_corners.glsl"
#include "snow_rings.glsl"
#include "snow_tracks.glsl"

#ifdef SKINNED
uniform float u_yields;  ///< How much farther it gives way in this frame, as a share of how far it had before, as u_tracks has it.

/// How far it gives way at the first touch. It yields faster the farther it has, so what only brushes it leaves hardly a mark.
const float TOUCH = 0.05;
#endif

in vec3 vPlace;

layout(location = 0) out float At;  ///< What u_tracksAt reads.

/// How far a thing at height @p y presses the snow at @p corner of ring @p ring, 1 for down to the ground: that on the top there, or that @p under it.
float presses(float y, int ring, ivec2 corner, bool under) {
    const SnowCorner snow = snowCorner(ring, corner, under);
    if (snow.height <= SNOW_NONE || snow.deep <= 0.0 || y < snow.height - snow.deep - TRACKS_UNDER) return 0.0;
    return clamp((snow.height - y) / snow.deep, 0.0, 1.0);
}

/// How far the thing at @p place presses the snow there, in the finest ring that shows it.
float pressesAt(vec3 place) {
    for (int ring = 0; ring < SNOW_RINGS; ++ring) {
        const ivec2 corner = ivec2(floor((place.xz / SNOW_TEXEL - vec2(snowFirst(ring))) / float(1 << ring)));
        if (min(corner.x, corner.y) < 0 || max(corner.x, corner.y) >= SNOW_CELLS) continue;
        return max(presses(place.y, ring, corner, false), presses(place.y, ring, corner, true));
    }
    return 0.0;
}

void main() {
    float pressed = pressesAt(vPlace);
#ifdef SKINNED
    const float before = max(texelFetch(u_tracks, ivec2(gl_FragCoord.xy), 0).r * float(TRACKS_LASTS) - u_tracksFilled, 0.0);
    pressed = min(pressed, before + u_yields * (before + TOUCH));
#endif
    if (pressed <= 0.0) discard;
    At = vPlace.y;
    gl_FragDepth = (u_tracksFilled + pressed) / float(TRACKS_LASTS);
}

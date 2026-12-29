/** Keeps the highest surface at each place, by the depth test: of all, or UNDER_LEVEL, of those that are ground. OVER_GROUND counts the others instead, of what stands there. */

#define SNOW_GROUND_ACCESS readonly
#include "snow_ground.glsl"
#include "snow_tile.glsl"

in float vHeight;
#ifdef OVER_GROUND
flat in float vTurned;
flat in float vFoot;

layout(location = 0) out vec2 Counted;  ///< As u_covers has it (snow_tile.glsl).
#else
uniform int u_bare;  ///< 1 for what carries no snow, however level it is.

layout(location = 0) out vec2 Seen;  ///< As u_tops has it (snow_tile.glsl).
#endif

/// What holds no snow is ground only where nothing else is: its depth is this share of what it would be, so that it loses to all that does.
const float LOSES = 1.0 / 1024.0;

void main() {
#ifdef OVER_GROUND
    const ivec2 at    = ivec2(gl_FragCoord.xy);
    const float level = texelFetch(u_level, at, 0).r;
    // What hangs over the ground is no wall, and its mesh may well have no underside.
    if (vFoot > level || vHeight <= texelFetch(u_ground, at, 0).r + SNOW_SAME) discard;
    Counted = (gl_FrontFacing ? vTurned : -vTurned) * vec2(vHeight > level, 1.0);
#else
    const float holds = u_bare != 0 ? 0.0 : snowHeldAt(length(vec2(dFdx(vHeight), dFdy(vHeight))) / SNOW_TEXEL);
    Seen = vec2(vHeight, holds);
#ifdef UNDER_LEVEL
    if (vHeight > texelFetch(u_level, ivec2(gl_FragCoord.xy), 0).r) discard;
    gl_FragDepth = holds > 0.0 ? gl_FragCoord.z : LOSES * gl_FragCoord.z;
#endif
#endif
}

/** What moves as it is seen from above, over a copy of the map of tracks (GLSnowTracks). SKINNED poses it first. */
layout(location = ATTR_POSITION) in vec3 aPos;
#include "instancing.glsl"

uniform vec2 u_corner;  ///< Where the copy of the map begins, on X and Z.

out vec3 vPlace;

void main() {
#ifdef SKINNED
    vPlace = instanceWorldPosition().xyz;
#else
    vPlace = (instanceModel() * vec4(aPos, 1.0)).xyz;
#endif
    const vec2 at = (vPlace.xz - u_corner) / (TRACKS_TEXEL * float(TRACKS_RES));
    gl_Position = vec4(at * 2.0 - 1.0, 0.5, 1.0);
}

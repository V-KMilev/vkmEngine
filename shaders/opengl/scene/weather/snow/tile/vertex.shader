/** What stands on the ground, as it is seen from above (GLSnowGround). */
layout(location = ATTR_POSITION) in vec3 aPos;
layout(location = ATTR_NORMAL) in vec3 aNormal;
#include "instancing.glsl"

uniform vec2 u_corner;   ///< Where the tile begins, on X and Z.
uniform vec2 u_heights;  ///< From where to where what stands on it reaches, in meters.

out float vHeight;
#ifdef OVER_GROUND
flat out float vTurned;  ///< -1 where the model matrix mirrors, so that its faces turn over.
flat out float vFoot;    ///< How low the object reaches, in meters.

const float UPRIGHT = 0.1;  ///< A face turns no more than this up or down.
const float RISES   = 0.3;  ///< One that comes up from the ground begins less than this over the foot of its object, in meters.
const float WALL    = 1.5;  ///< What keeps the wind out is higher than this, in meters.
#endif

void main() {
    const mat4 model = instanceModel();
    vec3 place = (model * vec4(aPos, 1.0)).xyz;
    const float edge = SNOW_TEXEL * float(SNOW_TILE + 2 * SNOW_BLOWN);
    vHeight = place.y;
#ifdef OVER_GROUND
    vec3 low, high;
    objectBox(instanceObject(), low, high);
    vFoot   = low.y;
    vTurned = determinant(mat3(model)) < 0.0 ? -1.0 : 1.0;
    // A pane thinner than a texel could be missed, so an upright face leans in by one as it comes up from the ground.
    const vec3 N = normalize(normalMatrix(model) * aNormal);
    if (abs(N.y) < UPRIGHT && high.y - low.y > WALL) place.xz -= SNOW_TEXEL * min((place.y - vFoot) / RISES, 1.0) * N.xz;
#endif
    // Half of the depth is left for what loses to all of these (LOSES in the fragment program).
    const float height = (place.y - u_heights.x) / max(u_heights.y - u_heights.x, 1.0);
    gl_Position = vec4((place.xz - u_corner) / edge * 2.0 - 1.0, 0.5 + 0.5 * clamp(height, 0.0, 1.0), 1.0);
}

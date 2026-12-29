/** The waters round the eye that lie level (GLLevelWaters). */

struct LevelWater {
    vec4 area;   ///< xy its least X and Z, zw its greatest.
    vec4 level;  ///< x how high its waves rise, y how high it lies without them.
};
layout(std430, binding = SSBO_LEVEL_WATERS) readonly buffer LevelWaters { LevelWater b_waters[]; };
uniform int u_waterCount;

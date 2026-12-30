/** What a tile of GLSnowGround's map is worked out from: its objects as they are seen from above. */

layout(binding = SNOW_SLOT_TOPS)   uniform sampler2D u_tops;    ///< The highest surface at each place: x how high it stands, in meters, SNOW_NONE for nothing, y the share of the snow that it holds, by how steep it is.
layout(binding = SNOW_SLOT_GROUND) uniform sampler2D u_ground;  ///< The highest one under the level that holds snow, or else the highest there, alike.
layout(binding = SNOW_SLOT_COVERS) uniform sampler2D u_covers;  ///< Of what stands on the ground, one for each surface that faces up, less one for each that faces down: x of those over the level, y of all that are over the ground. 0 is air, under a cover or in the open.
layout(binding = SNOW_SLOT_LEVEL)  uniform sampler2D u_level;   ///< Up to where a place is ground, in meters.

const float SNOW_SAME = 0.05;  ///< Two heights this near each other are one surface, in meters.

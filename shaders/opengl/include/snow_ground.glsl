/** What snow lies on round the eye, as it is seen from above (GLSnowGround). A place is a texel of the map, counted from the world's zero. */

struct SnowGround {
    float top;     ///< How high the highest thing wide enough to carry snow stands there, in meters, SNOW_NONE for nothing.
    float low;     ///< The ground there: the top itself in the open, else what lies under the cover, SNOW_NONE inside of a wall.
    uint  shares;  ///< What snowShares() reads.
};

const float SNOW_HOLDS = 0.75;  ///< A side no steeper than this holds all of its snow, in meters of height on a meter,
const float SNOW_STEEP = 1.7;   ///< and one as steep as this holds none.
const float SNOW_THINS = 0.45;  ///< Where no more than this share of the snow is blown in, it no longer lies deep, and what whitens the ground there thins out.

/// The share of its snow that a side so @p steep holds.
float snowHeldAt(float steep) {
    return 1.0 - smoothstep(SNOW_HOLDS, SNOW_STEEP, steep);
}

layout(std430, binding = SSBO_SNOW_GROUND) SNOW_GROUND_ACCESS buffer SnowGrounds { SnowGround b_snowGround[]; };

/// Of the snow that falls on open, level ground, the shares x that the top of @p ground holds and y that the ground under it does, by how steep they are, and z that is blown in as far as here: 1 in the open.
vec3 snowShares(SnowGround ground) {
    return unpackUnorm4x8(ground.shares).xyz;
}

int snowGroundIndex(ivec2 texel) {
    const ivec2 at = texel - SNOW_GROUND_RES * ivec2(floor(vec2(texel) / float(SNOW_GROUND_RES)));
    return at.y * SNOW_GROUND_RES + at.x;
}

ivec2 snowGroundTexel(vec2 place) {
    return ivec2(floor(place / SNOW_TEXEL));
}

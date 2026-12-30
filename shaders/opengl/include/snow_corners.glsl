/** The corners of the cells that the deep snow is laid out in (GLSnow), as snow/heights works them out. Each has two surfaces: on the top of its place, and on the ground under that. */

struct SnowCorner {
    float height;  ///< Of the surface, in meters, SNOW_NONE for none.
    float deep;    ///< How deep the snow is, in meters. At 0 and under none lies there, and the surface goes on so far under the ground.
    vec2  climbs;  ///< How steep the ground under it is along X and Z, in meters of height on a meter.
};

/// How high what it lies on stands.
float groundOf(SnowCorner corner) { return corner.height - corner.deep; }

/// Where the snow @p under a cover comes as high as that, it has buried it, and lies on the @p top alone; or it goes on past a cover that holds none.
void dropBuried(inout SnowCorner top, inout SnowCorner under) {
    if (min(top.height, under.height) <= SNOW_NONE || under.height < groundOf(top)) return;
    if (top.deep > 0.0) under.height = SNOW_NONE;
    else top.height = SNOW_NONE;
}

layout(binding = WEATHER_SLOT_SNOW) uniform sampler2DArray u_snow;  ///< A SnowCorner a texel, two layers a ring.

/// The layer of ring @p ring that holds the tops, or what is @p under them.
int snowLayer(int ring, bool under) {
    return 2 * ring + int(under);
}

SnowCorner snowCorner(int ring, ivec2 corner, bool under) {
    const vec4 held = texelFetch(u_snow, ivec3(SNOW_MARGIN + corner, snowLayer(ring, under)), 0);
    return SnowCorner(held.x, held.y, held.zw);
}

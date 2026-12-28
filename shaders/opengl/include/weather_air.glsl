/** What the weather has in the air: the fog, the rain and the snow that fall, and the snow, the spray and the dust that the wind tears off the ground (WeatherData::haze). It needs shadows.glsl, open_sky.glsl and wind.glsl first. */

#include "tiling_noise.glsl"

/// How far a gust thickens the air, and a lull thins it, as a share of how far it speeds the wind.
const float SHEETS = 0.7;

/// The wisps of what the wind tears off the ground: how wide one is, and how much longer than wide, in meters.
const float WISP      = 1.0;
const float WISP_LONG = 5.0;

/// The veils that a strong wind makes of what falls: how large they are, in meters, and how far thicker or thinner than the air round them.
const float VEIL       = 16.0;
const float VEIL_THICK = 0.5;

/// How high over the eye the haze of a rain stands, in meters: most of it is the spray that the rain beats up, and over it the clouds show again.
const float SPRAY_HIGH = 24.0;

/// How much of the haze of what falls is left at @p height. Snow is as thick up to the clouds.
float hazeLeft(float height) {
    const float over = max(height - u_camera.cameraPosition.y, 0.0) / SPRAY_HIGH;
    return mix(1.0, exp(-over * over), smoothstep(0.0, 0.3, u_weather.rain.x));
}

/// How thick what falls is at @p p, 1 on average. Seen @p wide meters across, the veils run into one.
float veilsAt(vec3 p, float wide) {
    const float shows = u_weather.air.z * VEIL_THICK * (1.0 - smoothstep(0.5 * VEIL, 2.0 * VEIL, wide));
    if (shows <= 0.0) return 1.0;
    const vec2 at = (p.xz / BLOWN_TILE - u_weather.cover.zw) * BLOWN_TILE / VEIL;
    return 1.0 + 2.0 * shows * (smoothstep(0.2, 0.8, valueNoise(vec3(at.x, 2.0 * p.y / VEIL, at.y), int(BLOWN_TILE / VEIL))) - 0.5);
}

/// How thick the wisps over the ground at @p at are, about 1 on average. Seen @p wide meters across, they run into one.
float wispsAt(vec2 at, float wide) {
    const float shows = 1.0 - smoothstep(0.5 * WISP, 2.0 * WISP, wide);
    if (shows <= 0.0) return 1.0;
    const vec2 moved = at / BLOWN_TILE - u_weather.cover.zw;
    float thick = 0.0;
    for (int i = -1; i <= 1; ++i) {
        const vec2 along = moved + float(i) * WISP_LONG / 3.0 * u_weather.wind.xy / BLOWN_TILE;
        thick += valueNoise(vec3(along * BLOWN_TILE / WISP, 0.5), int(BLOWN_TILE / WISP));
    }
    return mix(1.0, 2.4 * smoothstep(0.35, 0.75, thick / 3.0), shows);
}

/// The share of the light that the air takes over each meter.
struct Air {
    float white;    ///< What falls, and the snow and the spray that the wind tears off the ground.
    float fog;      ///< The fog and its dust, which have a tint.
    float indoors;  ///< Of the fog, what lies under a roof too.
};

/// The air on average over the way from @p from to @p to, seen @p wide meters across.
Air airBetween(vec3 from, vec3 to, float wide) {
    const vec3 middle = 0.5 * (from + to);
    Air air = Air(0.0, u_weather.fog.x * exp(-max(middle.y - u_weather.fog.y, 0.0) * u_weather.fog.z), 0.0);
    air.indoors = air.fog * u_weather.fog.w;
    if (u_weather.air.w <= 0.0) return air;
    const float open = openBetween(from, to);
    const float span = max(wide, distance(from, to));
    const float gust = open * max(1.0 + SHEETS * (gustAround(middle.xz, span) - 1.0), 0.0);

    air.fog   = air.indoors + gust * (air.fog - air.indoors);
    air.white = gust * u_weather.air.x * hazeLeft(middle.y) * veilsAt(middle, span) * (1.0 - smoothstep(0.9, 1.0, middle.y / CLOUD_FOOT));
    if (open > 0.0 && u_weather.air.y + u_weather.tint.w > 0.0 && openSkyKnows(middle) > 0.0) {
        const float top = topAt(middle);
        // Under the edge of a roof, or in a wall, where the way is still open in part: the layer lies on top.
        if (max(from.y, to.y) <= top) return air;

        // The mean of a layer that thins upward, from the lower end of the way to its upper one.
        const float over0 = max(min(from.y, to.y) - top, 0.0) / BLOWN_HIGH;
        const float over1 = (max(from.y, to.y) - top) / BLOWN_HIGH;
        const float layer = over1 - over0 < 1e-3 ? exp(-over0) : (exp(-over0) - exp(-over1)) / (over1 - over0);
        if (layer > 1e-3) {
            const float torn = open * layer * openSkyKnows(middle) * wispsAt(middle.xz, wide);
            air.white += torn * u_weather.air.y;
            air.fog   += torn * u_weather.tint.w;
        }
    }
    return air;
}

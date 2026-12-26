/** The wind, and how it bends a plant. WeatherBlock is WeatherUBO (frame/gl_weather.h). The gusts are Wind::at's (core/frame/weather/wind.cpp), term for term, and Wind::roomToSway holds the most that windBends moves a point. */

layout(std140, binding = UBO_WEATHER) uniform WeatherBlock {
    vec4 wind;                 ///< xy the way it blows along X and Z, z its speed between the gusts, w how much a gust adds.
    vec4 gusts[GUST_WAVES];
    vec4 flutter;
} u_weather;

/// The wind's speed at @p point on the XZ plane, its gusts included.
float windSpeedAt(vec2 point) {
    float gust = 0.0;
    for (int i = 0; i < GUST_WAVES; ++i) {
        const vec4 wave = u_weather.gusts[i];
        gust += wave.w * sin(dot(wave.xy, point) - wave.z);
    }
    return u_weather.wind.z * (1.0 + u_weather.wind.w * gust);
}

/// Where the wind moves @p at, a point of a plant in still air. The plant stands on @p foot and bends by @p sway (MaterialAsset::sway).
vec3 windBends(vec3 at, vec3 foot, float sway) {
    const float height = at.y - foot.y;
    if (sway <= 0.0 || height <= 0.0 || u_weather.wind.z <= 0.0) return at;

    const float speed = u_weather.wind.z * gustAround(foot.xz, LAG * u_weather.wind.z);
    const float push  = min(speed * speed / (WIND_STRONG * (WIND_STRONG + speed)), WIND_MOST);

    // The leaves shake as far as they can from half a strong breeze on, and faster from there. Their place in still air alone sets the beat, so that the parts of one plant stay joined.
    const float loose = min(distance(at.xz, foot.xz) / height, 1.0);
    const float stirs = min(2.0 * speed / WIND_STRONG, 1.0);
    const vec4  beat  = sin(u_weather.flutter + LEAF_WAVE * (at.zxzx + at.y));
    const vec2  shake = WIND_FLUTTER * loose * stirs * mix(beat.xy, beat.zw, u_weather.air.z);

    // A point turns about the foot, so that a plant keeps its length.
    const vec2 lean = sway * sqrt(height) * (push * u_weather.wind.xy + shake);
    return vec3(at.x, foot.y, at.z) + height * normalize(vec3(lean.x, 1.0, lean.y));
}

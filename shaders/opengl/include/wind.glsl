/** The wind, and how it bends a plant. The gusts are Wind::at's (core/frame/weather/wind.cpp), term for term, and Wind::roomToSway holds the most that windBends moves a point. */

#include "constants.glsl"
#include "weather.glsl"

const float LAG       = 0.25;  ///< A plant bends by the wind averaged over this long, in seconds: no stem follows a shorter gust.
const float LEAF_WAVE = 4.0;   ///< How far out of step two leaves shake that are a meter apart, in radians.

/// How much faster than between its gusts the wind blows round @p point on the XZ plane, on average over @p wide meters: 1 in still air.
float gustAround(vec2 point, float wide) {
    float gust = 0.0;
    for (int i = 0; i < GUST_WAVES; ++i) {
        const vec4 wave = u_weather.gusts[i];
        // Of a wave as long as that, nothing is left.
        const float left = max(1.0 - wide * length(wave.xy) / (2.0 * PI), 0.0);
        gust += left * wave.w * sin(dot(wave.xy, point) - wave.z);
    }
    return 1.0 + u_weather.wind.w * gust;
}

float gustAt(vec2 point) {
    return gustAround(point, 0.0);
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

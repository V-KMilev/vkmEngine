/** The scene's weather. WeatherBlock is WeatherUBO (frame/gl_weather.h). */

layout(std140, binding = UBO_WEATHER) uniform WeatherBlock {
    vec4 wind;                 ///< xy the way it blows along X and Z, z its speed between the gusts, w how much a gust adds.
    vec4 gusts[GUST_WAVES];
    vec4 flutter;
    vec4 clouds;               ///< How far the two halves of the clouds' pattern have drifted, in its tiles: the large clouds' xy, the small ones' zw.
    vec4 cover;                ///< x how much of the sky the clouds take, 0 for none, y the share of the sunlight that comes through the thickest.
    vec4 rain;                 ///< x how hard it rains, y how wet open ground is, z how far its puddles are filled, w the clock of the rings on them, in seconds.
} u_weather;

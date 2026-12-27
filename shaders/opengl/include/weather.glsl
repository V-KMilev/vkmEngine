/** The scene's weather. WeatherBlock is WeatherUBO (frame/gl_weather.h). */

layout(std140, binding = UBO_WEATHER) uniform WeatherBlock {
    vec4 wind;                 ///< xy the way it blows along X and Z, z its speed between the gusts, w how much a gust adds.
    vec4 gusts[GUST_WAVES];
    vec4 flutter;
    vec4 clouds;               ///< How far the two halves of the clouds' pattern have drifted, in its tiles: the large clouds' xy, the small ones' zw.
    vec4 cover;                ///< Of the clouds that the sky shows: x how much of it they take, 0 for none, y the share of the sunlight that comes through the thickest. zw how far the air has moved along X and Z, in tiles of BLOWN_TILE.
    vec4 before;               ///< xy the same of the clouds that the sky fades out, z how much of them is still seen, 0 to 1.
    vec4 rain;                 ///< x how hard it rains, y how wet open ground is, z how far its puddles are filled, w the clock of the rings on them, in seconds.
    vec4 snow;                 ///< x how far snow covers open ground.
    vec4 air;                  ///< The share of the light that it takes over each meter: x what falls, y the fog where it is thickest, z what the wind tears off the ground, right over it. w is how near the wind is to the hardest (Wind::strength), 0 to 1.
    vec4 flash;                ///< xyz toward a strike of lightning in the clouds, w how brightly it lights the ground here, 0 for no flash.
    vec4 strike;               ///< xy the way to it along X and Z, in meters, z how bright it is itself, w a number of its own, above 0 for one that falls to the ground and below 0 for one that stays in the clouds.
} u_weather;

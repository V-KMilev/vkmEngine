/** The bolt of a strike of lightning that falls to the ground: a forked line in the plane that stands at the strike and faces the eye. Its shape follows from the strike's number. It needs tiling_noise.glsl, flash.glsl and camera.glsl first. */

const int   BOLT_FORKS  = 5;
const float BOLT_WIDTH  = 2.5;    ///< In meters, with the air that glows round it.
const float BOLT_HALO   = 40.0;   ///< How far its light spreads in the air round it, in meters.
const float BOLT_LOST   = 0.06;   ///< The share of what the rain scatters that leaves its way: most of it goes on nearly straight. A fog spreads all of it.
const float BOLT_BRIGHT = 300.0;  ///< Its radiance, per unit of the clouds' at the strike.

/// A jagged line's step to the side at @p height, in meters: smaller bends on larger ones. @p line picks one line of many.
float boltBend(float height, int line) {
    float bend = 0.0;
    float cell = 420.0;
    float size = 110.0;
    for (int i = 0; i < 6; ++i) {
        const float at = height / cell;
        const int   k  = int(floor(at));
        bend += size * (mix(noiseHash(ivec3(k, line, i)), noiseHash(ivec3(k + 1, line, i)), fract(at)) - 0.5);
        cell *= 0.45;
        size *= 0.58;
    }
    return bend;
}

/// The light of a line that lies @p apart meters to the side, @p pixel the size of a pixel there; @p haze is the share of it that the air spreads round it.
float boltLine(float apart, float width, float pixel, float haze) {
    const float wide = max(width, 1.2 * pixel);
    const float core = 1.0 - smoothstep(0.25 * wide, 0.75 * wide, apart);
    return core * min(width / wide, 1.0) + haze * exp(-apart / BOLT_HALO);
}

/// The fog on average over the way from the eye to @p height, as a share of the thickest: it thins upward.
float fogUpTo(float height) {
    const float from = max(u_camera.cameraPosition.y - u_weather.fog.y, 0.0) * u_weather.fog.z;
    const float to   = max(height - u_weather.fog.y, 0.0) * u_weather.fog.z;
    return abs(to - from) < 1e-3 ? exp(-from) : (exp(-from) - exp(-to)) / (to - from);
}

/// The radiance of the bolt along @p dir.
vec3 boltAlong(vec3 dir) {
    if (u_weather.strike.w <= 0.0) return vec3(0.0);
    const float away   = max(length(u_weather.strike.xy), 1.0);
    const vec2  onward = u_weather.strike.xy / away;
    const float ahead  = dot(dir.xz, onward);
    if (ahead <= 0.0) return vec3(0.0);
    const float far    = away / ahead;
    const float height = u_camera.cameraPosition.y + far * dir.y;
    if (height < -50.0 || height > CLOUD_FOOT + 200.0) return vec3(0.0);
    const float side  = far * dot(dir.xz, vec2(-onward.y, onward.x));
    const float pixel = pixelAt(far);
    const int   line  = int(u_weather.strike.w) * (BOLT_FORKS + 1);

    const float fog   = u_weather.fog.x * fogUpTo(height);
    const float clear = exp(-far * (fog + BOLT_LOST * u_weather.air.x + 1.0 / CLOUD_AIR));
    const float haze  = 0.0006 + 0.004 * (1.0 - clear);

    float light = boltLine(abs(side - boltBend(height, line)), BOLT_WIDTH, pixel, haze);
    for (int i = 1; i <= BOLT_FORKS; ++i) {
        const vec3  chance = noiseHash3(ivec3(line, i, 31));
        const float top    = CLOUD_FOOT * mix(0.25, 0.95, chance.x);
        const float runs   = CLOUD_FOOT * mix(0.12, 0.40, chance.y);
        const float down   = (top - height) / runs;
        if (down < 0.0 || down > 1.0) continue;
        const float lean = (chance.z < 0.5 ? -1.0 : 1.0) * mix(0.35, 0.9, fract(chance.z * 2.0));
        const float at   = boltBend(top, line) + lean * (top - height) + boltBend(height, line + i) - boltBend(top, line + i);
        light += 0.45 * (1.0 - down) * boltLine(abs(side - at), 0.5 * BOLT_WIDTH, pixel, haze);
    }
    // The clouds hide where it begins.
    return FLASH_LIGHT * (BOLT_BRIGHT * u_weather.strike.z * light * clear * (1.0 - smoothstep(CLOUD_FOOT - 100.0, CLOUD_FOOT + 200.0, height)));
}

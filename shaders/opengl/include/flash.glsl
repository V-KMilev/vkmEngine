/** The light of a strike of lightning (Lightning, core/frame/weather/lightning.h): for a moment the clouds glow round it, and what lies open to the sky takes their light. */

#include "weather.glsl"

/// The radiance of the clouds at a strike as it begins, in the units of the sky's light.
const vec3 FLASH_LIGHT = vec3(1.9, 2.2, 2.7);

/// The share of a flash's light that comes from the whole sky, and not from where it strikes.
const float FLASH_ALL_ROUND = 0.55;

/// What a flash sends a surface of normal @p n that nothing hides from the sky, over PI: one that faces down sees none of it.
vec3 flashOn(vec3 n) {
    const float allRound = FLASH_ALL_ROUND * (0.5 + 0.5 * n.y);
    const float toward   = (1.0 - FLASH_ALL_ROUND) * max(dot(n, u_weather.flash.xyz), 0.0);
    return FLASH_LIGHT * (u_weather.flash.w * (allRound + toward));
}

/// What a smooth surface sees of a flash along @p dir, blurred as @p roughness does.
vec3 flashAlong(vec3 dir, float roughness) {
    const float toward = max(dot(dir, u_weather.flash.xyz), 0.0);
    const float lobe   = mix(toward * toward * toward * toward, 0.5 + 0.5 * toward, roughness);
    return FLASH_LIGHT * (u_weather.flash.w * mix(0.35, 1.6, lobe) * smoothstep(-0.2, 0.1, dir.y));
}

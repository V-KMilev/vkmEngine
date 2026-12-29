/** Where the clouds stand, and the shade they lay on what is under them. The lengths are Clouds' (core/frame/weather/clouds.h). */

#include "weather.glsl"

/// Two halves of one pattern, the large clouds (r) and the small (g), which drift apart slowly so that clouds change on their way. b is their body at CLOUD_SHADE_AT, which drifts with the large.
layout(binding = CLOUD_SLOT_COVER) uniform sampler2D u_cloudCover;

const float CLOUD_SHADE_AT    = 0.3;   ///< The height in the layer that tells best whether a cloud hides the sun, as a share of it.
const float CLOUD_SHADE_DEPTH = 30.0;  ///< The optical depth of the thickest cloud, for the sun behind it.

/// The pattern over @p point on the XZ plane. @p drift is how far its two halves have drifted, in its tiles.
float cloudPattern(vec2 point, vec4 drift) {
    const vec2 at = point / CLOUD_COVER_TILE;
    return textureLod(u_cloudCover, at - drift.xy, 0.0).r + textureLod(u_cloudCover, at - drift.zw, 0.0).g;
}

/// How much cloud stands over @p point, 0 to 1. @p drift is as in cloudPattern, and @p cover how much of the sky the clouds take.
float cloudOver(vec2 point, vec4 drift, float cover) {
    const float stand = cloudPattern(point, drift);
    const float edge  = mix(0.92, 0.12, cover);
    return smoothstep(edge - 0.10, edge + 0.22, stand);
}

float remapUp(float v, float from) {
    return clamp((v - from) / (1.0 - from), 0.0, 1.0);
}

/// How much of a cloud its top leaves at the share @p h of the layer's height, 0 to 1. It reaches the higher the more cloud stands there (@p over, as cloudOver says).
float underTop(float over, float h) {
    const float top = mix(0.25, 1.0, over);
    return smoothstep(top, top * 0.45, h);
}

/// How thick a cloud is, 0 to 1, where @p over cloud stands and its body is @p body: heaps with clear air between them, or one layer as far as the cover is @p closed. @p profile is what its foot and its top leave of it.
float cloudThickness(float over, float body, float profile, float closed) {
    const float heaps = remapUp(body * profile, 1.0 - mix(0.55, 0.88, over));
    const float layer = profile * (0.35 + 0.9 * body);
    return min(mix(heaps, layer, closed), 1.0) * over;
}

/// Whether the cover is closed, so that nothing of a directional light comes through it.
bool coverClosed() {
    return u_weather.cover.x > 0.0 && max(u_weather.cover.y, u_weather.before.z) <= 0.0;
}

/// The share of a directional light that clouds let through to @p point; @p L points toward the light. @p cover is how much of the sky they take, and the share that comes through the thickest.
float shadeUnder(vec2 cover, vec3 point, vec3 L) {
    if (cover.x <= 0.0) return 1.0;
    if (cover.y <= 0.0) return 0.0;
    const float height  = mix(CLOUD_FOOT, CLOUD_TOP, CLOUD_SHADE_AT);
    const vec2  crossed = point.xz + L.xz * ((height - point.y) / max(L.y, 0.02));
    const float over    = cloudOver(crossed, u_weather.clouds, cover.x);
    const float body    = textureLod(u_cloudCover, crossed / CLOUD_COVER_TILE - u_weather.clouds.xy, 0.0).b;
    const float closed  = 1.0 - cover.y / CLOUD_THROUGH;
    const float cloud   = cloudThickness(over, body, underTop(over, CLOUD_SHADE_AT), closed);
    return mix(cover.y, 1.0, exp(-CLOUD_SHADE_DEPTH * cloud));
}

/// The share of a directional light that the clouds in the sky let through to @p point; @p L points toward the light. New clouds take it as they fade in over the last, or the sun would go out at once where the edge of one passes.
float cloudShade(vec3 point, vec3 L) {
    const float shade = shadeUnder(u_weather.cover.xy, point, L);
    if (u_weather.before.z <= 0.0) return shade;
    return mix(shade, shadeUnder(u_weather.before.xy, point, L), u_weather.before.z);
}

/** A preview's last pass, in display values: the backdrop, the lit floor and its contact shadow, then the tonemapped asset over them by its coverage. The floor is the ground plane where each pixel's ray meets it. */
in vec2 vUV;

out vec4 FragColor;

layout(binding = PREVIEW_SLOT_SOURCE) uniform sampler2D u_asset;   ///< Tonemapped and premultiplied by its coverage, which alpha holds.
layout(binding = PREVIEW_SLOT_GROUND) uniform sampler2D u_ground;  ///< The blurred contact shadow, with mip levels.

uniform mat4  u_invViewProjection;  ///< Clip (z in -1..1) to world.
uniform vec3  u_eye;
uniform mat4  u_groundProjection;   ///< World to the contact shadow's clip space.
uniform float u_groundHeight;
uniform vec3  u_center;             ///< What the picture frames.
uniform float u_radius;             ///< The framed asset's bounding radius.
uniform vec3  u_backdrop;           ///< The backdrop's shade at the picture's edges.
uniform vec3  u_glow;               ///< The backdrop's shade behind the asset, which sets a dark asset apart.
uniform vec3  u_pool;               ///< The floor's shade under the asset.
uniform float u_floor;              ///< 1 draws a floor, 0 none (a sky is behind).
uniform float u_aspect;             ///< Width over height.

#include "noise.glsl"  // displayDither

const float GLOW_REACH    = 0.62;  ///< In half picture heights from the middle.
const float POOL_RADII    = 2.6;   ///< The reach of the floor's pool of light, in asset radii.
const float HORIZON       = 0.10;  ///< The ray's downward sine below which the floor fades into the backdrop.
const float CONTACT       = 0.62;  ///< How dark the tight shadow makes the floor where the asset touches it.
const float BODY          = 0.38;  ///< How dark the wide shadow under the asset's bulk makes it.
const float BODY_LEVEL    = 2.6;   ///< The mip level of u_ground that the wide shadow reads.

void main() {
    vec4 far = u_invViewProjection * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 ray = normalize(far.xyz / far.w - u_eye);

    vec2 off  = (vUV * 2.0 - 1.0) * vec2(u_aspect, 1.0) / GLOW_REACH;
    vec3 back = mix(u_backdrop, u_glow, exp(-dot(off, off)));
    if (u_floor > 0.0 && ray.y < 0.0 && u_eye.y > u_groundHeight) {
        vec3  point   = u_eye + ray * ((u_groundHeight - u_eye.y) / ray.y);
        float seen    = smoothstep(0.0, HORIZON, -ray.y);
        float away    = length(point.xz - u_center.xz) / (u_radius * POOL_RADII);
        back          = max(back, mix(back, u_pool, exp(-away * away * 2.0) * seen));

        vec4 clip = u_groundProjection * vec4(point, 1.0);
        vec2 uv   = clip.xy / clip.w * 0.5 + 0.5;
        vec2 edge = smoothstep(vec2(0.0), vec2(0.12), uv) * smoothstep(vec2(0.0), vec2(0.12), 1.0 - uv);
        float contact = textureLod(u_ground, uv, 0.0).r;
        float body    = textureLod(u_ground, uv, BODY_LEVEL).r;
        float shadow  = clamp(contact * CONTACT + body * BODY, 0.0, 1.0) * edge.x * edge.y * seen;
        back         *= 1.0 - shadow;
    }

    vec4 asset = texture(u_asset, vUV);
    FragColor  = vec4(displayDither(back * (1.0 - asset.a) + asset.rgb, gl_FragCoord.xy), 1.0);
}

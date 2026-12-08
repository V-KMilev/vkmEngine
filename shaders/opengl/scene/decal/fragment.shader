/** Lays a decal on the surfaces the prepass drew in its box, each pixel's surface from the depth and the G-buffer, as decalLayer gives it to the forward programs. Each target holds a sum of layers premultiplied in rgb and the share of the surface they cover in alpha, so the blend lays a newer decal over the older. */
#include "camera.glsl"
#include "depth.glsl"
#include "scene_gbuffer.glsl"

#define DECAL_BOXES
#include "decals.glsl"

layout(binding = DECAL_SLOT_DEPTH) uniform sampler2D u_depth;

flat in uint vDecal;

layout(location = 0) out vec4 o_albedo;
layout(location = 1) out vec4 o_normal;
layout(location = 2) out vec4 o_surface;

/// The world point the depth puts at @p texel.
vec3 scenePointAt(ivec2 texel) {
    const vec2 uv = (vec2(texel) + 0.5) / u_camera.viewport;
    return worldPosFromDepth(uv, texelFetch(u_depth, texel, 0).r, u_camera.invViewProjection);
}

/// The world step from @p P at @p texel to the next texel along @p axis: the shorter of the steps either side, which across an edge is the one on the same surface, as the forward programs' derivatives are.
vec3 stepAlong(ivec2 texel, ivec2 axis, vec3 P) {
    const ivec2 last      = ivec2(u_camera.viewport) - 1;
    const bool  hasAhead  = all(lessThanEqual(texel + axis, last));
    const bool  hasBehind = all(greaterThanEqual(texel - axis, ivec2(0)));
    const vec3  ahead     = hasAhead ? scenePointAt(texel + axis) - P : vec3(0.0);
    const vec3  behind    = hasBehind ? P - scenePointAt(texel - axis) : vec3(0.0);
    if (!hasAhead) return behind;
    if (!hasBehind) return ahead;
    return dot(ahead, ahead) <= dot(behind, behind) ? ahead : behind;
}

void main() {
    const ivec2 texel   = ivec2(gl_FragCoord.xy);
    const uint  landsOn = sceneLandsOn(texel);
    if (landsOn == 0u) discard;
    const vec3 P = scenePointAt(texel);
    if (any(greaterThan(abs(inDecalBox(vDecal, P)), vec3(0.5)))) discard;

    const vec3 Ng = normalize(mat3(u_camera.invView) * sceneNormalAt(texel));
    DecalLayer layer;
    if (!decalLayer(layer, vDecal, landsOn, P, Ng, stepAlong(texel, ivec2(1, 0), P), stepAlong(texel, ivec2(0, 1), P))) discard;
    o_albedo  = vec4(layer.albedo * layer.albedoShare, layer.albedoShare);
    o_normal  = vec4(layer.normal * layer.normalShare, layer.normalShare);
    o_surface = vec4(layer.surface * layer.surfaceShare, layer.surfaceShare);
}

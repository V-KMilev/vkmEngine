/** The material's maps, and the surface that sampleSurface reads from them and the material block at a uv. */

#include "material.glsl"
#include "brdf.glsl"

layout(binding = MATERIAL_SLOT_ALBEDO) uniform sampler2DArray u_albedoTexture;
layout(binding = MATERIAL_SLOT_NORMAL) uniform sampler2DArray u_normalTexture;
layout(binding = MATERIAL_SLOT_METALLIC_ROUGHNESS) uniform sampler2DArray u_metallicRoughnessTexture;
layout(binding = MATERIAL_SLOT_AO) uniform sampler2DArray u_aoTexture;
layout(binding = MATERIAL_SLOT_EMISSION) uniform sampler2DArray u_emissionTexture;
layout(binding = MATERIAL_SLOT_AO_METALLIC_ROUGHNESS) uniform sampler2DArray u_aoMetallicRoughnessTexture;
#ifdef LAYERED
// A layered material's layers, a layer of each array apiece, and each layer's share, on units that a layered material leaves free.
layout(binding = LAYER_SLOT_COLOR) uniform sampler2DArray u_layerColor;      ///< Albedo, and occlusion in alpha.
layout(binding = LAYER_SLOT_SURFACE) uniform sampler2DArray u_layerSurface;  ///< The normal's x and y, roughness and metallic.
layout(binding = MATERIAL_SLOT_ROUGHNESS) uniform sampler2DArray u_layerWeights;
#else
layout(binding = MATERIAL_SLOT_CLEARCOAT) uniform sampler2DArray u_clearcoatTexture;
layout(binding = MATERIAL_SLOT_TRANSMISSION) uniform sampler2DArray u_transmissionTexture;
layout(binding = MATERIAL_SLOT_METALLIC) uniform sampler2DArray u_metallicTexture;
layout(binding = MATERIAL_SLOT_ROUGHNESS) uniform sampler2DArray u_roughnessTexture;
#endif

/// The material's opacity at @p uv: its alpha times the albedo map's.
float sampledOpacity(vec2 uv) {
    return u_material.albedo.a * (hasTex(MATERIAL_SLOT_ALBEDO) ? texture(u_albedoTexture, mapAt(MATERIAL_SLOT_ALBEDO, uv)).a : 1.0);
}

struct Surface {
    vec3  albedo;
    float opacity;
    float coverage;            ///< How much of the surface is there, by its albedo map's alpha: no paint makes it more opaque.
    float metallic;
    float roughness;
    float ao;
    vec3  emission;
    vec3  normal;              ///< In the tangent frame: the normal map's, or straight up.
    // Lobe masks.
    float clearcoat;
    float transmission;
    float clearcoatRoughness;  ///< Clamped as roughness is.
};

/// The normal whose x and y are @p xy, all that a normal map holds (BC5 or RG8).
vec3 normalOf(vec2 xy) {
    return vec3(xy, sqrt(max(0.0, 1.0 - dot(xy, xy))));
}

#ifdef LAYERED
/// A share below this is left out, as it moves no 8-bit channel.
const float LAYER_SKIP = 1.0 / 512.0;

/// The scale of a layer's second, far read; not a simple ratio, so that the two repeats never line up.
const float LAYER_MACRO_SCALE = 0.137;

/// Layer @p i's color at @p at, whose screen gradients are @p dx and @p dy, and its occlusion in alpha. Where its maps repeat densely on screen, a far larger read is blended into the color, so that a far hillside is no grid of one tile.
vec4 layerColor(vec3 at, int i, vec2 dx, vec2 dy) {
    vec2  footprint = abs(dx) + abs(dy);
    float far       = 0.5 * smoothstep(0.004, 0.04, max(footprint.x, footprint.y));
    vec4  color     = textureGrad(u_layerColor, at, dx, dy);
    if (far > 0.0) {
        vec3 macroAt = vec3(at.xy * LAYER_MACRO_SCALE + vec2(0.31, 0.57), at.z);
        vec2 macroDx = dx * LAYER_MACRO_SCALE;
        vec2 macroDy = dy * LAYER_MACRO_SCALE;
        vec3 macro   = textureGrad(u_layerColor, macroAt, macroDx, macroDy).rgb;
        color.rgb    = mix(color.rgb, macro, far);
    }
    return color * vec4(u_material.layerTint[i].rgb, u_material.layerSurface[i].x);
}

/// The layered surface at @p uv, its albedo times @p tint (objectColor). Only the layers with a share are read, each at explicit gradients, so that skipping one leaves the others' mips as they were.
Surface sampleSurface(vec2 uv, vec3 tint) {
    vec4 share = texture(u_layerWeights, mapAt(MATERIAL_SLOT_ROUGHNESS, uv));
    share *= step(vec4(LAYER_SKIP), share / max(dot(share, vec4(1.0)), 1e-4));
    share /= max(dot(share, vec4(1.0)), 1e-4);
    const vec2 uvDx = dFdx(uv);
    const vec2 uvDy = dFdy(uv);

    vec2    normal = vec2(0.0);
    Surface s;
    s.albedo    = vec3(0.0);
    s.ao        = 0.0;
    s.roughness = 0.0;
    s.metallic  = 0.0;
    for (int i = 0; i < MATERIAL_MAX_LAYERS; ++i) {
        if (share[i] == 0.0) continue;
        vec2 scale   = u_material.layerTiling[i].xy;
        vec3 at      = vec3(uv * scale, float(i));
        vec2 dx      = uvDx * scale;
        vec2 dy      = uvDy * scale;
        vec4 color   = share[i] * layerColor(at, i, dx, dy);
        vec4 surface = textureGrad(u_layerSurface, at, dx, dy);
        s.albedo    += color.rgb;
        s.ao        += color.a;
        s.roughness += share[i] * (surface.b * u_material.layerSurface[i].y);
        s.metallic  += share[i] * (surface.a * u_material.layerSurface[i].z);
        normal      += share[i] * (surface.rg * 2.0 - 1.0) * u_material.layerTint[i].w;
    }
    s.albedo            *= tint;
    s.normal             = normalOf(normal);
    s.opacity            = 1.0;
    s.coverage           = 1.0;
    s.emission           = vec3(0.0);
    s.clearcoat          = 0.0;
    s.transmission       = 0.0;
    s.roughness          = clamp(s.roughness, MIN_ROUGHNESS, 1.0);
    s.clearcoatRoughness = 1.0;
    return s;
}
#else
/// The share of the light at @p uv that goes through the surface: its transmission times the mask's.
float sampledTransmission(vec2 uv) {
    return u_material.transmission * (hasTex(MATERIAL_SLOT_TRANSMISSION) ? texture(u_transmissionTexture, mapAt(MATERIAL_SLOT_TRANSMISSION, uv)).r : 1.0);
}

/// The surface at @p uv, its albedo times @p tint (objectColor).
Surface sampleSurface(vec2 uv, vec3 tint) {
    Surface s;

    s.albedo   = u_material.albedo.rgb * tint;
    s.coverage = 1.0;
    if (hasTex(MATERIAL_SLOT_ALBEDO)) {
        vec4 tex = texture(u_albedoTexture, mapAt(MATERIAL_SLOT_ALBEDO, uv));
        s.albedo  *= tex.rgb;
        s.coverage = tex.a;
    }
    s.opacity = u_material.albedo.a * s.coverage;

    s.metallic  = u_material.metallic;
    s.roughness = u_material.roughness;
    s.ao        = u_material.ao;
    s.emission  = u_material.emission.rgb * u_material.emission.a;

    s.normal = vec3(0.0, 0.0, 1.0);
    if (hasTex(MATERIAL_SLOT_NORMAL)) {
        s.normal     = normalOf(texture(u_normalTexture, mapAt(MATERIAL_SLOT_NORMAL, uv)).rg * 2.0 - 1.0);
        s.normal.xy *= u_material.normalScale;
    }

    // Combined maps win over separate ones when both are present.
    if (hasTex(MATERIAL_SLOT_AO_METALLIC_ROUGHNESS)) {
        vec3 amr = texture(u_aoMetallicRoughnessTexture, mapAt(MATERIAL_SLOT_AO_METALLIC_ROUGHNESS, uv)).rgb;
        s.ao        *= amr.r;
        s.roughness *= amr.g;
        s.metallic  *= amr.b;
    } else if (hasTex(MATERIAL_SLOT_METALLIC_ROUGHNESS)) {
        vec3 mr = texture(u_metallicRoughnessTexture, mapAt(MATERIAL_SLOT_METALLIC_ROUGHNESS, uv)).rgb;
        s.roughness *= mr.g;  // glTF: green = roughness
        s.metallic  *= mr.b;  // glTF: blue  = metallic
    } else {
        if (hasTex(MATERIAL_SLOT_METALLIC))  s.metallic  *= texture(u_metallicTexture, mapAt(MATERIAL_SLOT_METALLIC, uv)).r;
        if (hasTex(MATERIAL_SLOT_ROUGHNESS)) s.roughness *= texture(u_roughnessTexture, mapAt(MATERIAL_SLOT_ROUGHNESS, uv)).r;
    }

    if (hasTex(MATERIAL_SLOT_AO) && !hasTex(MATERIAL_SLOT_AO_METALLIC_ROUGHNESS)) {
        s.ao *= texture(u_aoTexture, mapAt(MATERIAL_SLOT_AO, uv)).r;
    }
    if (hasTex(MATERIAL_SLOT_EMISSION)) {
        s.emission *= texture(u_emissionTexture, mapAt(MATERIAL_SLOT_EMISSION, uv)).rgb;
    }

    s.clearcoat = u_material.clearcoat;
    if (hasTex(MATERIAL_SLOT_CLEARCOAT)) s.clearcoat *= texture(u_clearcoatTexture, mapAt(MATERIAL_SLOT_CLEARCOAT, uv)).r;

    s.transmission       = sampledTransmission(uv);
    s.roughness          = clamp(s.roughness, MIN_ROUGHNESS, 1.0);
    s.clearcoatRoughness = clamp(u_material.clearcoatRoughness, MIN_ROUGHNESS, 1.0);
    return s;
}
#endif

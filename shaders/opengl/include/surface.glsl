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
layout(binding = LAYER_SLOT_ALBEDO) uniform sampler2DArray u_layerAlbedo;
layout(binding = LAYER_SLOT_NORMAL) uniform sampler2DArray u_layerNormal;
layout(binding = LAYER_SLOT_SURFACE) uniform sampler2DArray u_layerSurface;  ///< ao, roughness, metallic.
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
    float metallic;
    float roughness;
    float ao;
    vec3  emission;
    // Lobe masks.
    float clearcoat;
    float transmission;
    float clearcoatRoughness;  ///< Clamped as roughness is.
};

#ifdef LAYERED
/// A share below this is left out, as it moves no 8-bit channel.
const float LAYER_SKIP = 1.0 / 512.0;

/// Each layer's share at a fragment, summing to one, and the mesh uv's screen gradients. Reads take the gradients explicitly, so that skipping a layer leaves the others' mips as they were.
struct LayerFrame {
    vec4 w;
    vec2 dx;
    vec2 dy;
};

LayerFrame layerFrame(vec2 uv) {
    vec4 w = texture(u_layerWeights, mapAt(MATERIAL_SLOT_ROUGHNESS, uv));
    w *= step(vec4(LAYER_SKIP), w / max(dot(w, vec4(1.0)), 1e-4));
    LayerFrame f;
    f.w  = w / max(dot(w, vec4(1.0)), 1e-4);
    f.dx = dFdx(uv);
    f.dy = dFdy(uv);
    return f;
}

/// Where layer @p i reads its maps at the mesh's @p uv.
vec3 layerAt(vec2 uv, int i) {
    return vec3(uv * u_material.layerTiling[i].xy, float(i));
}

/// The layers' tangent-space normal xy at @p uv, blended by share.
vec2 layeredNormalXY(vec2 uv) {
    LayerFrame f  = layerFrame(uv);
    vec2       xy = vec2(0.0);
    for (int i = 0; i < MATERIAL_MAX_LAYERS; ++i) {
        if (f.w[i] == 0.0) continue;
        vec2 scale = u_material.layerTiling[i].xy;
        vec2 rg    = textureGrad(u_layerNormal, layerAt(uv, i), f.dx * scale, f.dy * scale).rg;
        xy += f.w[i] * (rg * 2.0 - 1.0) * u_material.layerTint[i].w;
    }
    return xy;
}

/// The scale of a layer's second, far read; not a simple ratio, so that the two repeats never line up.
const float LAYER_MACRO_SCALE = 0.137;

/// Layer @p i's color at @p at, whose screen gradients are @p dx and @p dy. Where its maps repeat densely on screen, a far larger read is blended in, so that a far hillside is no grid of one tile.
vec3 layerAlbedo(vec3 at, int i, vec2 dx, vec2 dy) {
    vec2  footprint = abs(dx) + abs(dy);
    float far       = 0.5 * smoothstep(0.004, 0.04, max(footprint.x, footprint.y));
    vec3  albedo    = textureGrad(u_layerAlbedo, at, dx, dy).rgb;
    if (far > 0.0) {
        vec3 macroAt = vec3(at.xy * LAYER_MACRO_SCALE + vec2(0.31, 0.57), at.z);
        vec2 macroDx = dx * LAYER_MACRO_SCALE;
        vec2 macroDy = dy * LAYER_MACRO_SCALE;
        vec3 macro   = textureGrad(u_layerAlbedo, macroAt, macroDx, macroDy).rgb;
        albedo       = mix(albedo, macro, far);
    }
    return albedo * u_material.layerTint[i].rgb;
}

/// The layered surface at @p uv. Only the layers with a share are read.
Surface sampleSurface(vec2 uv) {
    LayerFrame f = layerFrame(uv);
    Surface    s;
    s.albedo    = vec3(0.0);
    s.ao        = 0.0;
    s.roughness = 0.0;
    s.metallic  = 0.0;
    for (int i = 0; i < MATERIAL_MAX_LAYERS; ++i) {
        if (f.w[i] == 0.0) continue;
        vec3 at      = layerAt(uv, i);
        vec2 scale   = u_material.layerTiling[i].xy;
        vec2 dx      = f.dx * scale;
        vec2 dy      = f.dy * scale;
        vec3 surface = textureGrad(u_layerSurface, at, dx, dy).rgb * u_material.layerSurface[i].xyz;
        s.albedo    += f.w[i] * layerAlbedo(at, i, dx, dy);
        s.ao        += f.w[i] * surface.r;
        s.roughness += f.w[i] * surface.g;
        s.metallic  += f.w[i] * surface.b;
    }
    s.opacity            = 1.0;
    s.emission           = vec3(0.0);
    s.clearcoat          = 0.0;
    s.transmission       = 0.0;
    s.roughness          = clamp(s.roughness, MIN_ROUGHNESS, 1.0);
    s.clearcoatRoughness = 1.0;
    return s;
}
#else
Surface sampleSurface(vec2 uv) {
    Surface s;

    s.albedo  = u_material.albedo.rgb;
    s.opacity = u_material.albedo.a;
    if (hasTex(MATERIAL_SLOT_ALBEDO)) {
        vec4 tex = texture(u_albedoTexture, mapAt(MATERIAL_SLOT_ALBEDO, uv));
        s.albedo  *= tex.rgb;
        s.opacity *= tex.a;
    }

    s.metallic  = u_material.metallic;
    s.roughness = u_material.roughness;
    s.ao        = u_material.ao;
    s.emission  = u_material.emission.rgb * u_material.emission.a;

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

    s.transmission = u_material.transmission;
    if (hasTex(MATERIAL_SLOT_TRANSMISSION)) s.transmission *= texture(u_transmissionTexture, mapAt(MATERIAL_SLOT_TRANSMISSION, uv)).r;

    s.roughness          = clamp(s.roughness, MIN_ROUGHNESS, 1.0);
    s.clearcoatRoughness = clamp(u_material.clearcoatRoughness, MIN_ROUGHNESS, 1.0);
    return s;
}
#endif

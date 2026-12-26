/** Lightmaps (GLLightmaps): each object's place in its page, and the page's layers: the share of sky each texel sees, then for each channel the baked shadows of fixed meshes (LightShadows::Baked) under its light. ObjectLightmap is GLLightmaps::ObjectLightmap. */

struct ObjectLightmap {
    vec4  scaleOffset;
    ivec4 page;
};

layout(std430, binding = SSBO_INSTANCE_LIGHTMAP) readonly buffer InstanceLightmaps {
    ObjectLightmap b_lightmaps[];
};

/// Where @p uv, a mesh's lightmap coordinates, lands in the page.
vec2 pageUV(ObjectLightmap lightmap, vec2 uv) {
    return uv * lightmap.scaleOffset.xy + lightmap.scaleOffset.zw;
}

layout(binding = LIGHTMAP_SLOT_PAGES) uniform sampler2DArray u_lightmapPages;

uniform int u_lightmapLayers;  ///< The layers a page takes; 0 while no object has a page.

/// A baked shadow above this counts as lit, so that a shadow there now comes from something that moves.
const float BAKED_LIT  = 0.99;
/// A baked shadow below this is the umbra, whatever else casts there.
const float BAKED_DARK = 0.01;

#include "bspline.glsl"

/// The baked shadow at @p uv of @p page of the light of @p channel: 1 lit, 0 shadowed. @p texels is the pixel's span in page texels: under one texel it reads B-spline filtered, else from the mip level of that size.
float lightmapShadow(vec2 uv, int page, int channel, vec2 texels) {
    const float layer = float(page * u_lightmapLayers + 1 + channel);
    const float span  = max(texels.x, texels.y);
    if (span >= 1.0) return textureLod(u_lightmapPages, vec3(uv, layer), log2(span)).r;
    vec2 at0, at1, g0, g1;
    bsplineReads(uv, vec2(textureSize(u_lightmapPages, 0).xy), at0, at1, g0, g1);
    return bsplineCombine(
        g0,
        g1,
        textureLod(u_lightmapPages, vec3(at0.x, at0.y, layer), 0.0),
        textureLod(u_lightmapPages, vec3(at1.x, at0.y, layer), 0.0),
        textureLod(u_lightmapPages, vec3(at0.x, at1.y, layer), 0.0),
        textureLod(u_lightmapPages, vec3(at1.x, at1.y, layer), 0.0)
    ).r;
}

/// The cosine-weighted share of sky that the texel at @p uv of @p page sees past the fixed meshes, below the horizon counted open: 1 open, 0 roofed over.
float lightmapSky(vec2 uv, int page) {
    return texture(u_lightmapPages, vec3(uv, float(page * u_lightmapLayers))).r;
}

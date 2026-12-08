/** Shadow sampling: the shadow block, the atlas and cube samplers and the lookups per light type, so that a surface and the fog see the same shadows. Every 2D lookup names its level, as the maps have level 0 alone and control flow varies per fragment. SHADOW_TILES_2D and MAX_SHADOW_CASTERS_CUBE come from the shader prelude (docs/render/lighting-inside.md, "Limits and the shader prelude"). */

#include "constants.glsl"
#include "camera.glsl"
#include "basis.glsl"
#include "depth.glsl"

/// Shadow2DGPU and ShadowCubeGPU (src/backend/opengl/frame/light/gl_shadow_block.h).
struct Shadow2D {
    mat4 lightVP;
    vec4 atlas;
    vec4 params;
    vec4 shape;
};
struct ShadowCube {
    vec4 posRange;
    vec4 params;
};

layout(std140, binding = UBO_SHADOW) uniform ShadowBlock {
    vec4 cascadeSplits;  ///< How far from the eye each cascade reaches.
    int  csmBase;        ///< The first 2D slot of what moves under the sun, a tile a cascade; -1 with no sun.
    int  csmCount;       ///< Active cascades.
    int  layerCount;     ///< How many of them have a sun layer, of what is fixed under the sun.
    int  moverCount;     ///< How many of them have anything in their tile.
    int  viewmodelSlot;  ///< The 2D slot that a viewmodel reads in place of those tiles; -1 for none.
    Shadow2D   layers[NUM_CASCADES];  ///< A layer of u_sunLayers each, read wrapping.
    Shadow2D   s2d[SHADOW_TILES_2D];
    ShadowCube scube[MAX_SHADOW_CASTERS_CUBE];
} u_shadow;

layout(binding = SHADOW_SLOT_ATLAS_2D) uniform sampler2DShadow u_shadowAtlas;
layout(binding = SHADOW_SLOT_SUN_LAYERS) uniform sampler2DShadow u_sunLayers;
/// Every point light's cube, a layer each.
layout(binding = SHADOW_SLOT_CUBE) uniform samplerCubeArrayShadow u_shadowCube;

/// Keeps @p uv a texel inside the tile, as a texel over its edge belongs to another light.
vec2 clampToTile(Shadow2D sm, vec2 uv, vec2 texel) {
    return clamp(uv, sm.atlas.xy + texel, sm.atlas.xy + sm.atlas.zw - texel);
}

/// sin(theta) of the light's angle off the normal. Both biases are in texels of the map at the receiver (Castano 2013): the point moves off the surface along N by SHADOW_NORMAL_BIAS texels times sin(theta), and the compare slides toward the light by SHADOW_BIAS texels times 1 + tan(theta), tan capped at 2.
float biasSin(float ndotl) {
    float nl = clamp(ndotl, 0.0, 1.0);
    return sqrt(1.0 - nl * nl);
}

/// The slide toward the light, in meters, for @p depthTexels texels of @p texel meters.
float biasSlide(float depthTexels, float texel, float ndotl) {
    float nl = max(clamp(ndotl, 0.0, 1.0), 1e-3);
    return depthTexels * texel * (1.0 + min(biasSin(ndotl) / nl, 2.0));
}

/// A tile's texel at @p worldPos, in meters. A spot's scales with the point's distance along its axis.
float tileTexel(Shadow2D sm, vec3 worldPos) {
    if (sm.shape.y <= 0.0) return sm.params.y;
    return sm.params.y * max((sm.lightVP * vec4(worldPos, 1.0)).w, sm.shape.y) / sm.params.z;
}

/// The atlas UV and biased reference depth of @p worldPos in tile @p sm; false outside it. @p N zero skips the normal offset, for a volume sample.
bool projectToTile(Shadow2D sm, vec3 worldPos, vec3 N, float ndotl, out vec2 atlasUV, out float ref) {
    bool perspective = sm.shape.y > 0.0;
    vec4 lc = sm.lightVP * vec4(worldPos, 1.0);
    if (lc.w <= 0.0) return false;

    float texel = tileTexel(sm, worldPos);
    float slide = biasSlide(sm.params.x, texel, ndotl);
    lc += sm.lightVP * vec4(N * (sm.shape.x * texel * biasSin(ndotl)), 0.0);
    if (lc.w <= 0.0) return false;
    vec3 proj = lc.xyz / lc.w * 0.5 + 0.5;
    if (proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0) {
        return false;
    }
    atlasUV = sm.atlas.xy + proj.xy * sm.atlas.zw;

    if (perspective) {
        // The slide along the ray shortens the axis distance by the slide times the ray's cosine off the axis.
        vec2  ndc    = proj.xy * 2.0 - 1.0;
        float cosOff = inversesqrt(1.0 + sm.shape.z * sm.shape.z * dot(ndc, ndc));
        ref = perspectiveDepth(sm.shape.y, sm.params.z, max(lc.w - slide * cosOff, sm.shape.y));
        return true;
    }
    // An orthographic depth unit is the tile's whole depth span (params.z).
    ref = proj.z - slide / sm.params.z;
    return true;
}

/// d(receiver depth)/d(atlas uv) in an orthographic tile, so that a tap off the point compares against the receiver's own plane. Clamped where the light grazes the plane.
vec2 receiverSlope(Shadow2D sm, vec3 N) {
    vec3 n = transpose(inverse(mat3(sm.lightVP))) * N;
    if (abs(n.z) < 1e-4) return vec2(0.0);
    return clamp(-n.xy / n.z, vec2(-sm.shape.w), vec2(sm.shape.w)) / sm.atlas.zw;
}

/// The same for a spot's perspective tile.
vec2 receiverSlopePerspective(Shadow2D sm, vec3 worldPos, vec3 N) {
    // NDC to window halves xy and z alike, so the ratio is the tile-uv slope.
    vec2 slope = receiverSlopeNDC(sm.lightVP, worldPos, N, 4.0 * tileTexel(sm, worldPos));
    return clamp(slope, vec2(-4.0), vec2(4.0)) / sm.atlas.zw;
}

/// Castano's PCF along one axis of a map's texel grid: three texels in two taps, smoothed by bilinear weights. @p f is where the point lies past the texel center below it; @p at is each tap's offset in texels from that center, and @p weight sums to one.
void filterAxis(float f, out vec2 at, out vec2 weight) {
    vec2 n = vec2(3.0 - 2.0 * f, 1.0 + 2.0 * f);
    at     = vec2(2.0 - f, f) / n + vec2(-1.0, 1.0);
    weight = n / 4.0;
}

/// Tile @p sm of @p map at @p uv in one compare, 1 lit to 0 shadowed. In a tile that @p wraps, a point past the edge comes round.
float compareTile(sampler2DShadow map, Shadow2D sm, vec2 uv, float ref, bool wraps) {
    vec2 texel = 1.0 / vec2(textureSize(map, 0));
    if (wraps) uv = sm.atlas.xy + fract((uv - sm.atlas.xy) / sm.atlas.zw) * sm.atlas.zw;
    return textureLod(map, vec3(clampToTile(sm, uv, texel), ref), 0.0);
}

/// PCF of tile @p sm of @p map about @p uv, 1 lit to 0 shadowed. Each tap compares against the receiver's plane, of @p slope, where it falls.
float filterTile(sampler2DShadow map, Shadow2D sm, vec2 uv, float ref, vec2 slope, bool wraps) {
    vec2 size   = vec2(textureSize(map, 0));
    vec2 grid   = uv * size + 0.5;
    vec2 center = floor(grid) - 0.5;
    vec2 atX, wX, atY, wY;
    filterAxis(grid.x - floor(grid.x), atX, wX);
    filterAxis(grid.y - floor(grid.y), atY, wY);
    float lit = 0.0;
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            vec2 at = (center + vec2(atX[i], atY[j])) / size;
            lit += wX[i] * wY[j] * compareTile(map, sm, at, ref + dot(slope, at - uv), wraps);
        }
    }
    return lit;
}

/// One tile's shadow at the point, 1 lit to 0 shadowed; off the map reads lit. Filtered on a @p surface, else one compare, as nothing there shows the map's texels.
float sample2DSlot(int slot, vec3 worldPos, vec3 N, float ndotl, bool surface) {
    Shadow2D sm = u_shadow.s2d[slot];
    vec2  atlasUV;
    float ref;
    if (!projectToTile(sm, worldPos, N, ndotl, atlasUV, ref)) return 1.0;
    if (!surface) return compareTile(u_shadowAtlas, sm, atlasUV, ref, false);
    vec2 slope = sm.shape.y > 0.0 ? receiverSlopePerspective(sm, worldPos, N) : receiverSlope(sm, N);
    return filterTile(u_shadowAtlas, sm, atlasUV, ref, slope, false);
}

/// What is fixed under the sun at the point, in one cascade's sun layer, 1 lit to 0 shadowed. A receiver past the layer's far end compares at that end, behind every caster. Filtered on a @p surface, else one compare.
float sampleLayer(int cascade, vec3 worldPos, vec3 N, float ndotl, bool surface) {
    Shadow2D sm     = u_shadow.layers[cascade];
    float    texel  = sm.params.y;
    vec3     offset = N * (sm.shape.x * texel * biasSin(ndotl));
    vec3     proj   = (sm.lightVP * vec4(worldPos + offset, 1.0)).xyz * 0.5 + 0.5;
    float    ref    = min(proj.z - biasSlide(sm.params.x, texel, ndotl) / sm.params.z, 1.0);
    vec2     uv     = sm.atlas.xy + proj.xy * sm.atlas.zw;
    if (!surface) return compareTile(u_sunLayers, sm, uv, ref, true);
    return filterTile(u_sunLayers, sm, uv, ref, receiverSlope(sm, N), true);
}

/// What one of the sun's tiles casts at the point, 1 lit to 0 shadowed. Filtered on a @p surface where the sun has a size and soft shadows are on (params.w), else one compare.
float sampleSunTile(int slot, vec3 worldPos, vec3 N, float ndotl, bool surface) {
    Shadow2D sm = u_shadow.s2d[slot];
    vec2  atlasUV;
    float ref;
    if (!projectToTile(sm, worldPos, N, ndotl, atlasUV, ref)) return 1.0;
    if (!surface || sm.params.w <= 0.0) return compareTile(u_shadowAtlas, sm, atlasUV, ref, false);
    return filterTile(u_shadowAtlas, sm, atlasUV, ref, receiverSlope(sm, N), false);
}

/// The share of a cascade's depth, at its far end, blended into the next.
const float CASCADE_BLEND = 0.1;

/// The share of the sun's shadow distance over which its shadow fades out.
const float SHADOW_FADE = 0.2;

/// The tightest cascade whose reach holds a point @p eyeDistance from the eye; -1 with no sun shadow. @p toNext runs 0..1 across the far blend band, 0 in the last cascade.
int cascadeOf(float eyeDistance, out float toNext) {
    toNext = 0.0;
    if (u_shadow.csmBase < 0 || u_shadow.csmCount <= 0) return -1;
    int ci = u_shadow.csmCount - 1;
    for (int i = 0; i < u_shadow.csmCount; ++i) {
        if (eyeDistance <= u_shadow.cascadeSplits[i]) { ci = i; break; }
    }
    if (ci < u_shadow.csmCount - 1) {
        float nearSplit = ci > 0 ? u_shadow.cascadeSplits[ci - 1] : 0.0;
        float farSplit  = u_shadow.cascadeSplits[ci];
        float band      = (farSplit - nearSplit) * CASCADE_BLEND;
        toNext = clamp((eyeDistance - (farSplit - band)) / band, 0.0, 1.0);
    }
    return ci;
}

/// The sun's shadow, blended across the cascade band and faded at its reach into @p beyond, which it is with no sun shadow. The darker of what moves (its tile, or @p onViewmodel the viewmodel's) and what is fixed (the sun layer).
float sampleCSMOver(vec3 worldPos, vec3 N, float ndotl, bool surface, float beyond, bool onViewmodel) {
    float eyeDistance = length(worldPos - u_camera.cameraPosition.xyz);
    float toNext;
    int   ci = cascadeOf(eyeDistance, toNext);
    if (ci < 0) return beyond;
    float far   = u_shadow.cascadeSplits[u_shadow.csmCount - 1];
    float reach = 1.0 - smoothstep(far * (1.0 - SHADOW_FADE), far, eyeDistance);
    if (reach <= 0.0) return beyond;
    // One call site for both cascades of the band, as each call site compiles a copy of the filter.
    int   last = toNext > 0.0 ? ci + 1 : ci;
    float lit  = 1.0;
    for (int c = ci; c <= last; ++c) {
        int   tile = c < u_shadow.moverCount ? u_shadow.csmBase + c : -1;
        if (onViewmodel) tile = u_shadow.viewmodelSlot;
        float one  = tile >= 0 ? sampleSunTile(tile, worldPos, N, ndotl, surface) : 1.0;
        if (c < u_shadow.layerCount && one > 0.0) {
            one = min(one, sampleLayer(c, worldPos, N, ndotl, surface));
        }
        lit = c == ci ? one : mix(lit, one, toNext);
    }
    return mix(beyond, lit, reach);
}

/// The distance along a cube face's axis, which is what that face's depth stores.
float majorAxis(vec3 v) {
    vec3 a = abs(v);
    return max(a.x, max(a.y, a.z));
}

/// One texel of a cube face at major-axis distance @p axis, in meters.
float cubeTexel(float axis) {
    return 2.0 * axis / float(textureSize(u_shadowCube, 0).x);
}

/// The depth a cube stores for the receiver's plane along @p dir from the light, slid @p slide meters toward the light. Where the light grazes the plane, the hit is held near the tap's own distance.
float cubeReference(vec3 dir, vec3 onPlane, vec3 N, float slide, float nearPlane, float farPlane) {
    float dn = dot(dir, N);
    float t  = abs(dn) > 1e-4 ? clamp(dot(onPlane, N) / dn, 0.5, 2.0) : 1.0;
    vec3  q  = dir * t;
    float r  = length(q);
    float axis = majorAxis(q) * max(r - slide, nearPlane) / max(r, 1e-6);
    return perspectiveDepth(nearPlane, farPlane, axis);
}

/// The cube's compare along @p dir from the light, against the receiver's plane there (cubeReference).
float cubeTap(vec3 dir, vec3 rel, vec3 N, float layer, float slide, float nearPlane, float farPlane) {
    return texture(u_shadowCube, vec4(dir, layer), cubeReference(dir, rel, N, slide, nearPlane, farPlane));
}

/// PCF of a point light's cube about @p rel, with filterAxis's taps on the grid of the face that the point falls on. A tap past the face's edge reads across it.
float filterCube(vec3 rel, vec3 N, float layer, float slide, float nearPlane, float farPlane) {
    // The face's two axes that its texels run along, and its own.
    vec3 a = abs(rel);
    mat3 face;
    if (a.x >= a.y && a.x >= a.z) {
        face = mat3(vec3(0.0, 0.0, 1.0), vec3(0.0, 1.0, 0.0), vec3(sign(rel.x), 0.0, 0.0));
    } else if (a.y >= a.z) {
        face = mat3(vec3(1.0, 0.0, 0.0), vec3(0.0, 0.0, 1.0), vec3(0.0, sign(rel.y), 0.0));
    } else {
        face = mat3(vec3(1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), vec3(0.0, 0.0, sign(rel.z)));
    }
    vec3  onFace = rel * face;
    float axis   = max(onFace.z, 1e-6);
    float size   = float(textureSize(u_shadowCube, 0).x);
    vec2  grid   = (onFace.xy / axis * 0.5 + 0.5) * size + 0.5;
    vec2  center = floor(grid) - 0.5;
    vec2  atX, wX, atY, wY;
    filterAxis(grid.x - floor(grid.x), atX, wX);
    filterAxis(grid.y - floor(grid.y), atY, wY);
    float lit = 0.0;
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            vec3 dir = face * (vec3((center + vec2(atX[i], atY[j])) / size * 2.0 - 1.0, 1.0) * axis);
            lit += wX[i] * wY[j] * cubeTap(dir, rel, N, layer, slide, nearPlane, farPlane);
        }
    }
    return lit;
}

/// A point light's shadow in one compare, slid by its depth bias, for a point with no surface.
float sampleCubeHard(int slot, vec3 worldPos) {
    ShadowCube sc = u_shadow.scube[slot];
    vec3 rel = worldPos - sc.posRange.xyz;
    if (length(rel) > sc.posRange.w) return 1.0;
    float slide = biasSlide(sc.params.x, cubeTexel(majorAxis(rel)), 1.0);
    float ref   = cubeReference(rel, rel, vec3(0.0), slide, sc.params.y, sc.posRange.w);
    return texture(u_shadowCube, vec4(rel, float(slot)), ref);
}

/// A point light's shadow, biased as a tile is, in the cube's texels at the receiver. The cube array has one level, so the derivatives that its compare implies choose nothing.
float sampleCube(int slot, vec3 worldPos, vec3 N, float ndotl) {
    ShadowCube sc = u_shadow.scube[slot];   // A UBO array takes any index.
    float farPlane  = sc.posRange.w;
    vec3  rel       = worldPos - sc.posRange.xyz;
    if (length(rel) > farPlane) return 1.0;

    float texel = cubeTexel(majorAxis(rel));
    rel += N * (sc.params.z * texel * biasSin(ndotl));
    float slide = biasSlide(sc.params.x, texel, ndotl);
    return filterCube(rel, N, float(slot), slide, sc.params.y, farPlane);
}

/// A light's shadow on a surface; lit for a light with no shadow slot. @p Ng is the geometric normal, which the biases follow; the sun's shadow fades at its reach into @p sunBeyond, and @p onViewmodel takes what moves from the viewmodel's tile.
float surfaceShadow(int type, int slot, vec3 worldPos, vec3 Ng, float ndotl, float sunBeyond, bool onViewmodel) {
    if (slot < 0) return 1.0;
    if (type == LIGHT_DIRECTIONAL) return sampleCSMOver(worldPos, Ng, ndotl, true, sunBeyond, onViewmodel);
    if (type == LIGHT_SPOT)        return sample2DSlot(slot, worldPos, Ng, ndotl, true);
    if (type == LIGHT_POINT)       return sampleCube(slot, worldPos, Ng, ndotl);
    return 1.0;
}

/// A light's shadow at a point with no surface, in one compare a map; lit for a light with no shadow slot.
float pointShadow(int type, int slot, vec3 worldPos) {
    if (slot < 0) return 1.0;
    if (type == LIGHT_DIRECTIONAL) return sampleCSMOver(worldPos, vec3(0.0), 1.0, false, 1.0, false);
    if (type == LIGHT_SPOT)        return sample2DSlot(slot, worldPos, vec3(0.0), 1.0, false);
    if (type == LIGHT_POINT)       return sampleCubeHard(slot, worldPos);
    return 1.0;
}

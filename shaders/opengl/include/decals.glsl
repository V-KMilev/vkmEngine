/** The view's decals as GLDecalBins holds them: their records, from the first drawn, their materials, and for each cell of a grid over those in sight a bit for each decal whose box reaches it. A gap, which lands on nothing, lays nothing. The prepass's surfaces take the decals from one draw of every box (scene/decal); the alpha-masked and transparent ones lay them per fragment from the cells, in the forward programs built with DECAL_CELLS. Both compute a decal's layer here, alike. Define DECAL_CELLS_WRITE before including it to bin, DECAL_BOXES to draw the boxes; with neither, layDecals lays them on a forward fragment, which needs camera.glsl and surface.glsl first. */

struct Decal {
    vec4  toBox[3];   ///< World to its unit cube: a point p lies at dot(row, vec4(p, 1)).
    vec4  tint;       ///< Its color, and its strength in w.
    float angleFade;
    uint  material;   ///< Its place in b_decalMaterials.
    uint  landsOn;    ///< DECAL_LANDS_* bits.
    uint  pad;
};

struct DecalMaterial {
    vec4  albedo;   ///< The albedo factor, and in w the opacity: the share of its color that covers.
    vec4  surface;  ///< Roughness, metallic, occlusion and normal scale.
    uvec4 maps;     ///< x: its layer of the decal arrays; y: DECAL_MAP_* bits.
};

layout(std430, binding = SSBO_DECALS) readonly buffer Decals { Decal b_decals[]; };
layout(std430, binding = SSBO_DECAL_MATERIALS) readonly buffer DecalMaterials { DecalMaterial b_decalMaterials[]; };

/// Point @p local of decal @p d's unit cube in the world, back through its world-to-box rows.
vec3 decalWorldOf(Decal d, vec3 local) {
    const mat3 toWorld = inverse(transpose(mat3(d.toBox[0].xyz, d.toBox[1].xyz, d.toBox[2].xyz)));
    return toWorld * (local - vec3(d.toBox[0].w, d.toBox[1].w, d.toBox[2].w));
}

/// World point @p p in decal @p decal's unit cube, read alone, as most decals a fragment tries miss it.
vec3 inDecalBox(uint decal, vec3 p) {
    const vec4 q = vec4(p, 1.0);
    return vec3(dot(b_decals[decal].toBox[0], q), dot(b_decals[decal].toBox[1], q), dot(b_decals[decal].toBox[2], q));
}

#if defined(DECAL_CELLS_WRITE) || defined(DECAL_CELLS)
#ifdef DECAL_CELLS_WRITE
layout(std430, binding = SSBO_DECAL_CELLS) buffer DecalCells { uint b_decalCells[]; };
#else
layout(std430, binding = SSBO_DECAL_CELLS) readonly buffer DecalCells { uint b_decalCells[]; };
#endif

uniform int   u_decalWords;  ///< The words of decal bits a cell holds.
uniform vec4  u_decalGrid;   ///< The grid's low corner in the world, and in w a cell's edge.
uniform ivec3 u_decalCells;  ///< The grid's cells along each axis.

/// The summary words a cell holds: a bit for each of its words of decal bits.
uint decalSummaries() {
    return (uint(u_decalWords) + 31u) / 32u;
}

/// Where summary word @p s of cell @p cell lies in b_decalCells: every cell's summaries come first.
uint decalSummaryAt(uint cell, uint s) {
    return cell * decalSummaries() + s;
}

/// Where word @p w of cell @p cell's decal bits lies.
uint decalWordAt(uint cell, uint w) {
    const uvec3 cells = uvec3(u_decalCells);
    return cells.x * cells.y * cells.z * decalSummaries() + cell * uint(u_decalWords) + w;
}

/// World point @p p in cells from the grid's low corner.
vec3 decalGridAt(vec3 p) {
    return (p - u_decalGrid.xyz) / u_decalGrid.w;
}

/// The cell at grid point @p at, each axis clamped into the grid: a box's corner rounded past its edge still lands in it.
uvec3 decalCellAt(vec3 at) {
    return uvec3(clamp(floor(at), vec3(0.0), vec3(u_decalCells) - 1.0));
}

uint decalCellIndex(uvec3 cell) {
    const uvec3 cells = uvec3(u_decalCells);
    return cell.x + cells.x * (cell.y + cells.y * cell.z);
}
#endif

#if defined(DECAL_BOXES) || defined(DECAL_CELLS)
layout(binding = DECAL_SLOT_COLOR) uniform sampler2DArray u_decalColor;      ///< Albedo, sampled decoded, its alpha the shape.
layout(binding = DECAL_SLOT_SURFACE) uniform sampler2DArray u_decalSurface;  ///< Normal x and y, roughness, metallic.

/// What one decal lays where it lands: its color and the share of the surface's color it covers; its roughness, metallic and occlusion and the share of the surface's they take; its normal and the share of the surface's that takes, none without a normal map, so that it keeps the bumps under it as thin paint does.
struct DecalLayer {
    vec3  albedo;
    float albedoShare;
    vec3  surface;
    float surfaceShare;
    vec3  normal;
    float normalShare;
};

/// Decal @p decal's layer at world point @p P, of a surface it lands on by @p landsOn (DECAL_LANDS_* bits); false where it lays nothing. @p Ng is the geometric normal, @p dPdx and @p dPdy P's screen derivatives.
bool decalLayer(out DecalLayer layer, uint decal, uint landsOn, vec3 P, vec3 Ng, vec3 dPdx, vec3 dPdy) {
    layer = DecalLayer(vec3(0.0), 0.0, vec3(0.0), 0.0, vec3(0.0), 0.0);
    const vec3 local = inDecalBox(decal, P);
    if (any(greaterThan(abs(local), vec3(0.5)))) return false;
    const Decal d = b_decals[decal];
    if ((d.landsOn & landsOn) == 0u) return false;
    // It projects down its box's Z, so a surface facing back up that axis takes it; it fades over the last fifth of each half of the box's depth.
    const float facing = dot(Ng, normalize(d.toBox[2].xyz));
    const float ends   = 1.0 - smoothstep(0.4, 0.5, abs(local.z));
    const float fade   = smoothstep(0.0, max(d.angleFade, 1e-3), facing) * ends * d.tint.w;
    if (fade <= 0.0) return false;

    const DecalMaterial m    = b_decalMaterials[d.material];
    const uint          maps = m.maps.y;
    if ((maps & DECAL_MAP_COMING) != 0u) return false;
    // Its maps fill its box, however the material repeats them on a mesh.
    const vec3 at = vec3(local.xy + 0.5, float(m.maps.x));
    const vec2 dx = vec2(dot(d.toBox[0].xyz, dPdx), dot(d.toBox[1].xyz, dPdx));
    const vec2 dy = vec2(dot(d.toBox[0].xyz, dPdy), dot(d.toBox[1].xyz, dPdy));

    vec4 color = vec4(m.albedo.rgb * d.tint.rgb, 1.0);
    if ((maps & DECAL_MAP_COLOR) != 0u) color *= textureGrad(u_decalColor, at, dx, dy);
    vec4 surfaceTexel = vec4(0.5, 0.5, 1.0, 1.0);
    if ((maps & (DECAL_MAP_NORMAL | DECAL_MAP_SURFACE)) != 0u) surfaceTexel = textureGrad(u_decalSurface, at, dx, dy);

    const float shape = color.a * fade;
    layer.albedo       = color.rgb;
    layer.albedoShare  = shape * m.albedo.a;
    layer.surface      = vec3(m.surface.x * surfaceTexel.z, m.surface.y * surfaceTexel.w, m.surface.z);
    layer.surfaceShare = shape;
    // A normal map's shape lies on the geometric normal in the box's frame.
    if ((maps & DECAL_MAP_NORMAL) != 0u) {
        const vec3  T  = normalize(d.toBox[0].xyz - Ng * dot(Ng, d.toBox[0].xyz));
        const vec3  B  = normalize(d.toBox[1].xyz - Ng * dot(Ng, d.toBox[1].xyz));
        const vec2  xy = (surfaceTexel.xy * 2.0 - 1.0) * m.surface.w;
        const float z  = sqrt(max(0.0, 1.0 - dot(xy, xy)));
        layer.normal      = normalize(T * xy.x + B * xy.y + Ng * z);
        layer.normalShare = shape;
    }
    return true;
}
#endif

#if !defined(DECAL_CELLS_WRITE) && !defined(DECAL_BOXES)
/// Below this a share moves no 8-bit channel, so what lies under it is not read.
const float DECAL_SKIP = 1.0 / 512.0;

/// What the decals laid so far, top first: each layer's sum and the share of the surface's own still showing.
struct DecalLayers {
    vec3  albedo;
    float albedoLeft;
    vec3  surface;
    float surfaceLeft;
    vec3  normal;
    float normalLeft;
};

#ifdef DECAL_CELLS
/// Lays @p layer under what @p laid holds: the blend the box draw makes, newest first.
void layUnder(inout DecalLayers laid, DecalLayer layer) {
    laid.albedo      += laid.albedoLeft * layer.albedoShare * layer.albedo;
    laid.albedoLeft  *= 1.0 - layer.albedoShare;
    laid.surface     += laid.surfaceLeft * layer.surfaceShare * layer.surface;
    laid.surfaceLeft *= 1.0 - layer.surfaceShare;
    laid.normal      += laid.normalLeft * layer.normalShare * layer.normal;
    laid.normalLeft  *= 1.0 - layer.normalShare;
}

/// The decals of the cell of world point @p P that land on @p landsOn, laid newest first until nothing under shows.
DecalLayers decalsOfCell(vec3 P, vec3 Ng, uint landsOn, vec3 dPdx, vec3 dPdy) {
    DecalLayers laid = DecalLayers(vec3(0.0), 1.0, vec3(0.0), 1.0, vec3(0.0), 1.0);
    // The grid holds every box as far as the view sees, so past half a cell beyond it none reaches; within that half a point takes the edge cell, as a box's rounded corner does.
    const vec3 at = decalGridAt(P);
    if (any(lessThan(at, vec3(-0.5))) || any(greaterThan(at, vec3(u_decalCells) + 0.5))) return laid;
    const uint cell   = decalCellIndex(decalCellAt(at));
    bool       hidden = false;
    for (int summary = int(decalSummaries()) - 1; summary >= 0 && !hidden; --summary) {
        uint words = b_decalCells[decalSummaryAt(cell, uint(summary))];
        while (words != 0u && !hidden) {
            const uint word = uint(summary) * 32u + uint(findMSB(words));
            words &= ~(1u << (word & 31u));
            uint bits = b_decalCells[decalWordAt(cell, word)];
            while (bits != 0u && !hidden) {
                const uint bit = uint(findMSB(bits));
                bits &= ~(1u << bit);
                DecalLayer layer;
                if (!decalLayer(layer, word * 32u + bit, landsOn, P, Ng, dPdx, dPdy)) continue;
                layUnder(laid, layer);
                hidden = laid.albedoLeft < DECAL_SKIP && laid.surfaceLeft < DECAL_SKIP && laid.normalLeft < DECAL_SKIP;
            }
        }
    }
    return laid;
}
#else
/// What the box draw laid on the prepass's surfaces (GLDecalLayers): each a sum of layers, and the share of the surface they cover.
layout(binding = 0, rgba16f) uniform readonly image2D u_laidAlbedo;
layout(binding = 1, rgba16f) uniform readonly image2D u_laidNormal;
layout(binding = 2, rgba8) uniform readonly image2D u_laidSurface;

uniform int u_decalLayers;  ///< 1 while the frame's decals were laid by the box draw.

/// What the box draw laid at @p texel; false where it laid nothing. Every decal lays a surface share at least as large as its others, so the other layers are read only where that shows.
bool decalsLaidAt(out DecalLayers laid, ivec2 texel) {
    const vec4 surface = imageLoad(u_laidSurface, texel);
    if (surface.a < DECAL_SKIP) return false;
    const vec4 albedo = imageLoad(u_laidAlbedo, texel);
    const vec4 normal = imageLoad(u_laidNormal, texel);
    laid = DecalLayers(albedo.rgb, 1.0 - albedo.a, surface.rgb, 1.0 - surface.a, normal.xyz, 1.0 - normal.w);
    return true;
}
#endif

/**
 * Lays on @p s and on its shading normal @p N the decals over world point @p P that land on what it is (@p landsOn, DECAL_LANDS_* bits), the newest on top, before it is lit: the cell's decals in a DECAL_CELLS program, which draws only while the frame has cells; else what the box draw laid. Where its albedo map has no hole, a see-through surface turns as opaque as the color laid on it, and refracts the less. @p Ng is the geometric normal.
 */
void layDecals(inout Surface s, inout vec3 N, vec3 P, vec3 Ng, uint landsOn) {
#ifdef DECAL_CELLS
    // Taken before the walk, where derivatives hold.
    const DecalLayers laid = decalsOfCell(P, Ng, landsOn, dFdx(P), dFdy(P));
#else
    DecalLayers laid;
    if (u_decalLayers == 0 || !decalsLaidAt(laid, ivec2(gl_FragCoord.xy))) return;
#endif

    s.albedo       = laid.albedo + laid.albedoLeft * s.albedo;
    s.roughness    = clamp(laid.surface.x + laid.surfaceLeft * s.roughness, MIN_ROUGHNESS, 1.0);
    s.metallic     = laid.surface.y + laid.surfaceLeft * s.metallic;
    s.ao          *= laid.surface.z + laid.surfaceLeft;
    s.opacity      = mix(s.coverage, s.opacity, laid.albedoLeft);
    s.transmission *= laid.albedoLeft;
    N              = normalize(laid.normal + laid.normalLeft * N);
}
#endif

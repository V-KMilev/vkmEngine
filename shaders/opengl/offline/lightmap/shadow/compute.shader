/** How much of a baked light's source each texel of a lightmap page sees past the fixed casters (GLLightmapBaker), into the light's channel: 1 lit, 0 in its shadow; for the sky, the share of the directions the casters hide. Percentage-closer soft shadows (Fernando 2005) at a bake's tap counts, each compare a bilinearly weighed gather of four depths. A point light's faces are drawn wider than 90 degrees, so that a disk near a face's edge stays on it. */
layout(local_size_x = GROUP_IMAGE, local_size_y = GROUP_IMAGE) in;

#include "basis.glsl"
#include "constants.glsl"
#include "depth.glsl"

layout(binding = LIGHTMAP_BAKE_SLOT_POSITION) uniform sampler2D      u_position;
layout(binding = LIGHTMAP_BAKE_SLOT_NORMAL)   uniform sampler2D      u_normal;
layout(binding = LIGHTMAP_BAKE_SLOT_DEPTH)    uniform sampler2DArray u_depth;

layout(binding = 0, rgba8) uniform image2DArray u_mask;
layout(binding = 1, r16f)  uniform image2DArray u_skyLeft;  ///< The sky summed so far, the bake's own.
layout(binding = 2, r8)    uniform writeonly image2DArray u_sky;  ///< The sky as the page keeps it.

uniform int   u_page;
uniform int   u_row;            ///< The page's row that the scratch's first row is.
uniform ivec2 u_held;           ///< The texels of the scratch that its receivers take, from its first.
uniform ivec2 u_origin;         ///< The first texel of the rows this dispatch bakes.
uniform int   u_channel;
uniform int   u_kind;           ///< A LIGHTMAP_KIND_*.
uniform mat4  u_viewProj[6];    ///< Depth runs from 0 near to 1 far (GLDepth::shadowProjection).
uniform vec3  u_lightPos;
uniform vec3  u_lightDir;       ///< The way the light travels (sun, spot).
uniform float u_source;         ///< Sun: the tan of its angular radius. Spot, point: its radius, in meters.
uniform float u_near;           ///< Spot, point: the maps' near plane.
uniform float u_far;            ///< Spot, point: the far plane, the light's reach. Sun: the depth the map spans. In meters.
uniform float u_texel;          ///< A map texel in meters; spot, point: at a meter along the map's axis.
uniform float u_reach;          ///< The widest search and filter, in map texels.
uniform vec3  u_skyward[6];     ///< Sky: each map's way toward the sky.
uniform float u_skyShare;       ///< Sky: what a direction hidden head-on takes off the sky seen.

const int   SEARCH_TAPS = 32;   ///< Per doubling of a search's distance.
const int   TAPS        = 256;  ///< A filter's at the most, as many steps as the page's 8-bit channel holds.
const int   SKY_TAPS    = 8;    ///< Each direction's; many overlap into a penumbra.
const float SKY_RADIUS  = 1.5;  ///< In map texels.

/// A filter's taps over a disk @p radius texels wide: one a texel it covers, up to TAPS.
int tapsOver(float radius) {
    return min(int(PI * (radius + 1.0) * (radius + 1.0)), TAPS);
}

/// Tap @p i of a spiral over a unit disk, @p r from its center. Not turned by per-pixel noise, whose grain only a temporal filter hides.
vec2 spiral(int i, float r) {
    const float theta = float(i) * GOLDEN_ANGLE;
    return r * vec2(cos(theta), sin(theta));
}

/// Tap @p i of @p n spread evenly over a unit disk (Vogel).
vec2 vogelTap(int i, int n) {
    return spiral(i, sqrt((float(i) + 0.5) / float(n)));
}

/// The four depths about @p at in a map @p size texels across, and their bilinear weights. Gathered from the corner they share, as the hardware rounds a place between two footprints its own way.
vec4 gatherDepths(vec2 at, vec2 size, int layer, out vec4 weights) {
    const vec2 f = fract(at * size - 0.5);
    weights = vec4((1.0 - f.x) * f.y, f.x * f.y, f.x * (1.0 - f.y), (1.0 - f.x) * (1.0 - f.y));
    return textureGather(u_depth, vec3(at + (0.5 - f) / size, float(layer)), 0);
}

/// The distance from the light of depth @p d of the map, in meters along its axis.
float distanceOf(float d) {
    return u_kind == LIGHTMAP_KIND_SUN ? d * u_far : perspectiveAxis(u_near, u_far, d);
}

/// The radius in map texels of the penumbra that the edge of a caster @p blocker from the light casts on a receiver @p receiver from it, in meters along the map's axis.
float penumbra(float receiver, float blocker) {
    const float gap  = max(receiver - blocker, 0.0) * u_source;
    const float wide = u_kind == LIGHTMAP_KIND_SUN ? gap : gap / (blocker * receiver);
    return clamp(wide / u_texel, 1.0, u_reach);
}

/// d(depth)/d(uv) of the receiver's plane in the map, from points of it @p eps meters off, so that a tap off the texel compares against the surface where it falls.
vec2 receiverSlope(vec3 at, vec3 N, int layer, float eps) {
    // The map's uv is half its NDC; its depth is the NDC's own.
    const vec2 slope = 2.0 * receiverSlopeNDC(u_viewProj[layer], at, N, eps);
    return clamp(slope, vec2(-64.0), vec2(64.0));
}

/// The receiver's plane's depth @p off its place in the map, no farther than a texel nothing is drawn in.
float planeDepth(float ref, vec2 slope, vec2 off) {
    return min(ref + dot(slope, off), 1.0);
}

/// The share lit of a disk of @p taps compares @p radius texels wide about @p uv.
float litShare(vec2 uv, float ref, vec2 slope, int layer, float radius, int taps) {
    const vec2 size = vec2(textureSize(u_depth, 0).xy);
    float lit = 0.0;
    for (int i = 0; i < taps; ++i) {
        const vec2 at = uv + vogelTap(i, taps) * radius / size;
        vec4 weights;
        const vec4 d = gatherDepths(at, size, layer, weights);
        lit += dot(weights, vec4(greaterThanEqual(d, vec4(planeDepth(ref, slope, at - uv)))));
    }
    return lit / float(taps);
}

/// The sky at @p texel, whose surface is at @p P facing @p N: each direction above its horizon that a caster hides takes its cosine's share off what is left.
void bakeSky(ivec3 texel, vec3 P, vec3 N) {
    float hidden = 0.0;
    for (int layer = 0; layer < 6; ++layer) {
        const vec3  toSky  = u_skyward[layer];
        const float facing = dot(N, toSky);
        if (facing <= 0.0) continue;
        // Off the surface by a texel, and toward the sky by one: the compares follow its plane.
        const vec3 lifted = P + (N + toSky) * u_texel;
        const vec3 ndc    = (u_viewProj[layer] * vec4(lifted, 1.0)).xyz;
        const vec2 slope  = receiverSlope(lifted, N, layer, 4.0 * u_texel);
        hidden += (1.0 - litShare(ndc.xy * 0.5 + 0.5, ndc.z, slope, layer, SKY_RADIUS, SKY_TAPS)) * facing;
    }
    const float left = max(imageLoad(u_skyLeft, texel).r - hidden * u_skyShare, 0.0);
    imageStore(u_skyLeft, texel, vec4(left));
    imageStore(u_sky, texel, vec4(left));
}

void main() {
    const ivec2 texel = ivec2(gl_GlobalInvocationID.xy) + u_origin;
    if (any(greaterThanEqual(texel, u_held))) return;
    const vec4 position = texelFetch(u_position, texel, 0);
    if (position.w == 0.0) return;

    const ivec3 paged = ivec3(texel.x, texel.y + u_row, u_page);
    const vec3  P     = position.xyz;
    const vec3  N     = normalize(texelFetch(u_normal, texel, 0).xyz);
    if (u_kind == LIGHTMAP_KIND_SKY) {
        bakeSky(paged, P, N);
        return;
    }

    vec3  toLight  = -u_lightDir;
    float mapTexel = u_texel;
    int   layer    = 0;
    if (u_kind != LIGHTMAP_KIND_SUN) {
        const vec3 from = P - u_lightPos;
        // Past its reach the channel is another's.
        if (length(from) > u_far) return;
        toLight = -normalize(from);
        float axis = dot(from, u_lightDir);
        // A point light's face: the one its axis is nearest.
        if (u_kind == LIGHTMAP_KIND_POINT) {
            const vec3 a = abs(from);
            axis  = max(a.x, max(a.y, a.z));
            layer = axis == a.x ? (from.x > 0.0 ? 0 : 1)
                : axis == a.y ? (from.y > 0.0 ? 2 : 3)
                : (from.z > 0.0 ? 4 : 5);
        }
        mapTexel *= max(axis, u_near);
    }

    // Off the surface by what the map's texels can be wrong by, toward the light; a further lift slides the shadow along the ground.
    const vec3 lifted = P + N * (2.0 * mapTexel) + toLight * mapTexel;
    const vec4 clip   = u_viewProj[layer] * vec4(lifted, 1.0);
    const vec3 ndc    = clip.xyz / clip.w;
    const vec2 uv     = ndc.xy * 0.5 + 0.5;
    // Outside a spot's cone, which lights nothing there.
    if (clip.w <= 0.0 || any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return;

    const vec2  size     = vec2(textureSize(u_depth, 0).xy);
    const float receiver = distanceOf(ndc.z);
    const vec2  slope    = receiverSlope(lifted, N, layer, 4.0 * mapTexel);

    // The casters nearer the light whose penumbra reaches the texel. A tap's place does not depend on how far the search goes.
    const int searched = int(ceil(log2(1.0 + u_reach) * float(SEARCH_TAPS)));
    float sum   = 0.0;
    float count = 0.0;
    for (int i = 0; i < searched; ++i) {
        const float r  = exp2((float(i) + 0.5) / float(SEARCH_TAPS)) - 1.0;
        const vec2  at = uv + spiral(i, r) / size;
        vec4 weights;
        const vec4 d   = gatherDepths(at, size, layer, weights);
        const vec4 hit = weights * vec4(lessThan(d, vec4(planeDepth(ndc.z, slope, at - uv))));
        for (int k = 0; k < 4; ++k) {
            const float blocker = distanceOf(d[k]);
            const float counted = penumbra(receiver, blocker) >= r ? hit[k] : 0.0;
            sum   += blocker * counted;
            count += counted;
        }
    }

    float lit = 1.0;
    if (count > 0.0) {
        const float radius = penumbra(receiver, sum / count);
        lit = litShare(uv, ndc.z, slope, layer, radius, tapsOver(radius));
    }
    vec4 mask = imageLoad(u_mask, paged);
    mask[u_channel] = lit;
    imageStore(u_mask, paged, mask);
}

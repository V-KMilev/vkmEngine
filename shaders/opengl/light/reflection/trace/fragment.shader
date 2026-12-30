/** Reflection trace: where each glossy pixel's ray meets the scene or ends in the sky, marched in screen space against this frame's depth and bisected to the texel. The ray reflects the interpolated G-buffer normal, as one ray per pixel would turn a normal map into a speckle of hits and misses. */

out vec4 Hit;  ///< xy the hit's uv, z its trust (0 for none), w its chain level over the last. A ray of wet ground that ends in the sky hits it where the picture shows it, and one that meets nothing tells where it ends.

layout(binding = POST_SLOT_SCENE_COLOR)   uniform sampler2D u_sceneColor;
layout(binding = POST_SLOT_SCENE_DEPTH)   uniform sampler2D u_sceneDepth;
layout(binding = REFLECT_SLOT_WEIGHT)     uniform sampler2D u_weight;

uniform float u_maxLod;        ///< The color chain's last level.
uniform int   u_traceStep;     ///< Pixels a hit stands for on each axis: 1, or 2 at half resolution and for wet ground.

#include "../scene_read.glsl"
#include "../found.glsl"

/// A mirror takes the most steps, a lobe BLURRED_ROUGHNESS wide or wider the fewest, as its blur hides a thin object that a coarse march skips.
const int   MAX_STEPS         = 32;
const int   MIN_STEPS         = 12;
const int   REFINE            = 5;
const float BLURRED_ROUGHNESS = 0.6;

/// What hides a ray for longer than this, in meters of depth, is a house that it ends in, and no post or branch that it passes behind.
const float HIDES = 1.5;

const float SKY_FAR = 1e4;  ///< How far off a ray that ends in the sky is taken to meet it, in meters.

const float BLUR_REACHES = 2.0;  ///< How far the color of a level of the chain holds what is beside it, in its texels.

/// Where the view-space point @p p lies on the picture, xy 0 to 1, and z its window depth. A straight way stays straight in it.
vec3 onPicture(vec3 p) {
    const vec4 h = u_camera.projection * vec4(p, 1.0);
    return vec3(h.xy / h.w * 0.5 + 0.5, h.z / h.w);
}

/// The view depth of the place @p at of a ray over the picture.
float rayDepth(vec3 at) {
    return linearizeViewDepth(at.z, u_camera.invProjection);
}

/// Whether the place @p at of a ray over the picture lies in front of what the frame shows at @p texel.
bool isInFront(vec3 at, ivec2 texel) {
    return nearerDepth(at.z, texelFetch(u_sceneDepth, texel, 0).r) == at.z;
}

/// Whether the surface that the frame shows at @p texel turns its back to a ray along @p dir. One with no normal is taken as it is.
bool turnsAway(ivec2 texel, vec3 dir) {
    return sceneHasNormal(texel) && dot(sceneNormalAt(texel), dir) > 0.0;
}

/// How much the scene's depth changes across one texel at @p texel along the surface: the smaller one-sided difference on each axis, so that an edge is not taken for a slope. @p last is the picture's last texel.
float depthSpanAt(ivec2 texel, ivec2 last) {
    const float here  = sceneDepthAt(texel);
    const float left  = abs(here - sceneDepthAt(max(texel - ivec2(1, 0), ivec2(0))));
    const float right = abs(sceneDepthAt(min(texel + ivec2(1, 0), last)) - here);
    const float down  = abs(here - sceneDepthAt(max(texel - ivec2(0, 1), ivec2(0))));
    const float up    = abs(sceneDepthAt(min(texel + ivec2(0, 1), last)) - here);
    return max(min(left, right), min(down, up));
}

void main() {
    Hit = vec4(0.0);

    // The pixel at the corner of the block this hit stands for.
    const ivec2 texel     = ivec2(gl_FragCoord.xy) * u_traceStep;
    const vec4  weight    = texelFetch(u_weight, texel, 0);
    const float roughness = weight.a;
    if (!tracesReflection(weight)) return;

    const float depth = texelFetch(u_sceneDepth, texel, 0).r;
    if (isFarDepth(depth) || !sceneHasNormal(texel)) return;
    // A viewmodel's squashed depth is not where it is, so it keeps the reflection the forward pass gave it.
    if (inViewmodelBand(depth)) return;

    const vec3 n = sceneNormalAt(texel);
    if (onFilm(n, roughness) != (u_film == FILM_ALONE)) return;

    const vec2 size  = vec2(textureSize(u_sceneDepth, 0));
    const vec3 at    = sceneViewPosAt(texel, size);
    const vec3 toEye = viewToViewer(at);
    const vec3 dir   = reflect(-toEye, n);

    // Lifted off its own surface by what the depth can resolve there.
    vec3 p0 = at + n * depthTolerance(at);

    // Cut short of the near plane: a point behind the eye projects onto the wrong side of the screen.
    const float near = u_camera.zNear;
    if (p0.z > -near) return;
    float len = SSR_MAX_DISTANCE;
    if (dir.z > 0.0) len = min(len, (-near - p0.z) / dir.z * 0.99);
    const vec3 from = onPicture(p0);
    const vec3 way  = onPicture(p0 + dir * len) - from;

    // How much of the sky the environment's light held back from the surface: in the open nothing, and its own reflection of the sky stays, with the detail of its normal map. Wet ground asks for all of it.
    const float heldBack = u_film == FILM_ALONE ? 1.0 : 1.0 - texelFetch(u_sceneColor, texel, 0).a;
    const bool  seeksSky = heldBack > 0.0 && dir.z < 0.0;

    // Stop where the ray leaves the picture, or else in the sky if it seeks that.
    float tSky = seeksSky ? (onPicture(p0 + dir * SKY_FAR).z - from.z) / way.z : 1.0;
    if (way.x > 0.0) tSky = min(tSky, (1.0 - from.x) / way.x);
    if (way.x < 0.0) tSky = min(tSky, -from.x / way.x);
    if (way.y > 0.0) tSky = min(tSky, (1.0 - from.y) / way.y);
    if (way.y < 0.0) tSky = min(tSky, -from.y / way.y);
    const float tEnd = min(tSky, 1.0);

    const ivec2 last   = ivec2(size) - 1;
    const float texels = length(way.xy * tEnd * size);
    const float budget = mix(float(MAX_STEPS), float(MIN_STEPS), min(roughness / BLURRED_ROUGHNESS, 1.0));
    const int   steps  = int(clamp(texels, 1.0, budget));
    const float stepT  = tEnd / float(steps);
    const float texelT = tEnd / max(texels, 1.0);

    float tSeen  = 0.0;    // Where it was last in front of what the frame shows.
    float met    = -1.0;   // Where on the screen the ray meets the scene.
    float passed = -1.0;   // Or where it went behind something that hides what it meets.
    float ends   = 0.0;    // Hidden as far as this view depth, it ended where the frame does not show it.
    bool  behind = false;  // Past a crossing that was refused, not yet out in front.
    for (int i = 1; i <= MAX_STEPS + 1; ++i) {
        if (i > steps + 1) break;
        // One more step leads on to the sky, too far to meet anything.
        const bool  beyond = i > steps;
        const float t      = beyond ? tSky : stepT * float(i);
        const vec3  ray    = from + t * way;

        // In front of what the frame shows: keep going.
        if (isInFront(ray, min(ivec2(ray.xy * size), last))) {
            tSeen  = t;
            behind = false;
            if (rayDepth(ray) < ends) passed = -1.0;
            continue;
        }
        // Behind an object, only a crossing from in front is bisected, or every step behind it would bisect again.
        if (behind) continue;
        behind = true;

        // Crossed since the last step: bisect to a texel. At a real surface the gap closes; behind an edge it stays open.
        float hi = t;
        for (int r = 0; r < REFINE; ++r) {
            const float mid     = 0.5 * (tSeen + hi);
            const vec3  between = from + mid * way;
            if (isInFront(between, min(ivec2(between.xy * size), last))) tSeen = mid;
            else                                                         hi    = mid;
        }
        if (beyond) continue;

        const vec3  edge     = from + tSeen * way;
        const vec3  hit      = from + hi * way;
        const ivec2 hitTexel = min(ivec2(hit.xy * size), last);
        const float hitZ     = rayDepth(hit);
        const float gap      = hitZ - sceneDepthAt(hitTexel);
        const float step     = hitZ - rayDepth(edge);
        // The texel's own depth span too, which outgrows the bisected step on a surface seen edge-on.
        if (gap > 2.0 * abs(step) + depthSpanAt(hitTexel, last) + hitZ * 0.004) {
            // It went behind something. Should it end there, what it lands on is hidden, and most like the surface that it passed first. One that faces away did not stop it, and the sky is no surface: the environment shows it, without a lamp that hangs before it.
            const ivec2 edgeTexel = min(ivec2(edge.xy * size), last);
            if (dir.z < 0.0 && passed < 0.0 && !isFarDepth(texelFetch(u_sceneDepth, edgeTexel, 0).r)) {
                passed = tSeen;
                ends   = rayDepth(edge) + (turnsAway(edgeTexel, dir) ? SSR_MAX_DISTANCE : HIDES);
            }
            continue;
        }

        // The frame does not show the side that the ray meets.
        if (turnsAway(hitTexel, dir)) {
            passed = -1.0;
            continue;
        }

        met = hi;
        break;
    }

    const bool isHidden = met < 0.0 && passed >= 0.0;
    if (isHidden) met = passed;
    // It ends in the sky if that is the last that it was in front of.
    const bool inSky = met < 0.0 && seeksSky && showsSky((from + tSeen * way).xy);
    // The lobe of wet ground reaches as far where its ray meets nothing, and the streaks ask there too.
    if (met < 0.0 && !inSky && u_film != FILM_ALONE) return;

    vec3       hit  = from + (met >= 0.0 ? met : tEnd) * way;
    const vec3 hitP = inSky ? SKY_FAR * dir : unproject(hit.xy, hit.z, u_camera.invProjection);
    const float traveled = length(hitP - p0);

    // The lobe widens with the GGX alpha and the distance traveled, in texels.
    const float perTexel = u_camera.projection[1][1] * 0.5 * size.y
        / (cameraIsPerspective() ? -hitP.z : 1.0);
    const float cone     = 2.0 * traveled * roughness * roughness * perTexel;
    const float lod      = clamp(log2(max(cone, 1.0)), 0.0, u_maxLod);
    // Read from so far before the edge that the blur does not hold what hides the rest, but not from the ray's first half, which can lie on the mirror itself.
    const float blur = BLUR_REACHES * max(cone, 1.0) * texelT;
    if (isHidden) hit.xy -= min(blur, 0.5 * met) * way.xy;
    if (inSky) {
        // Of wet ground's sky only the place counts, as its light is the environment's.
        const bool  endsThere = u_film != FILM_ALONE && !showsSky((from + (tSeen + blur) * way).xy);
        const float place     = endsThere ? tSeen - min(blur, 0.5 * tSeen) : tSeen;
        // At a texel's middle, as whoever reads it asks once more whether that shows the sky.
        hit.xy = (floor((from + place * way).xy * size) + 0.5) / size;
    }

    // Faded at the screen edge and the ray's end, so that neither draws a line.
    const vec2 border = min(hit.xy, 1.0 - hit.xy);
    float trust = smoothstep(0.0, 0.06, min(border.x, border.y));
    trust *= inSky ? heldBack : 1.0 - smoothstep(0.8, 1.0, traveled / SSR_MAX_DISTANCE);
    Hit = vec4(hit.xy, met >= 0.0 || inSky ? trust : 0.0, lod / max(u_maxLod, 1.0));
    // Wet ground that finds nothing but the sky shows it already.
    if (met < 0.0 && (!inSky || u_film == FILM_ALONE)) return;
    // Read first, so that once marked the texel is not written by every hit after.
    if (imageLoad(u_found, ivec2(0)).r == 0u) imageStore(u_found, ivec2(0), uvec4(1u));
}

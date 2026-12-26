/** How the screen-space reflection reads the scene. Needs u_sceneDepth declared. */

#include "depth.glsl"
#include "camera.glsl"
#include "scene_gbuffer.glsl"

/// Whether a trace replaces what the pixel reflects. The forward pass zeroes the weight of a material too rough for one.
bool tracesReflection(vec4 weight) {
    return dot(weight.rgb, vec3(1.0)) > 0.0;
}

/// Smoother than this, a pixel traced at full resolution reads its own hit alone, so that a mirror keeps its picture's pixels.
const float MIRROR_ROUGHNESS = 0.09;

uniform int u_film;  ///< How this program takes wet ground: FILM_NONE, FILM_LEFT or FILM_ALONE.

/// Whether a surface of view-space normal @p n lies level, as the ground does.
bool liesLevel(vec3 n) {
    return dot(n, u_camera.view[1].xyz) > 0.985;
}

/// Whether the hit of a pixel of normal @p n and @p roughness is one of those traced apart: wet ground is so flat and blurred that a ray stands for four pixels.
bool onFilm(vec3 n, float roughness) {
    return u_film != FILM_NONE && roughness >= MIRROR_ROUGHNESS && liesLevel(n);
}

/// Linear view depth at @p texel, the sky past anything a ray reaches.
float sceneDepthAt(ivec2 texel) {
    return linearSceneDepth(texelFetch(u_sceneDepth, texel, 0).r, u_camera.invProjection);
}

/// Whether the picture shows the sky at @p at, which may lie past its edges.
bool showsSky(vec2 at) {
    if (any(lessThan(at, vec2(0.0))) || any(greaterThanEqual(at, vec2(1.0)))) return false;
    return isFarDepth(texelFetch(u_sceneDepth, ivec2(at * vec2(textureSize(u_sceneDepth, 0))), 0).r);
}

/// The view-space position at @p texel of a picture @p size texels across.
vec3 sceneViewPosAt(ivec2 texel, vec2 size) {
    const vec2 uv = (vec2(texel) + 0.5) / size;
    return unproject(uv, texelFetch(u_sceneDepth, texel, 0).r, u_camera.invProjection);
}

/// How far off a surface at view position @p p its depth can resolve it.
float depthTolerance(vec3 p) {
    return 0.01 + 0.002 * -p.z;
}

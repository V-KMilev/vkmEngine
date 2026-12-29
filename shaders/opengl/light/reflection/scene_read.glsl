/** How the screen-space reflection reads the scene. Needs u_sceneDepth declared. */

#include "depth.glsl"
#include "camera.glsl"
#include "scene_gbuffer.glsl"

/// Whether a trace replaces what the pixel reflects. The forward pass zeroes the weight of a material too rough for one.
bool tracesReflection(vec4 weight) {
    return dot(weight.rgb, vec3(1.0)) > 0.0;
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

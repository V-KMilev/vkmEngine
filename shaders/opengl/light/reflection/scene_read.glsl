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

/// The view-space position at @p texel of a picture @p size texels across.
vec3 sceneViewPosAt(ivec2 texel, vec2 size) {
    const vec2  uv    = (vec2(texel) + 0.5) / size;
    const float depth = texelFetch(u_sceneDepth, texel, 0).r;
    const vec4  p     = u_camera.invProjection * vec4(uv * 2.0 - 1.0, depth, 1.0);
    return p.xyz / p.w;
}

/// How far off a surface at view position @p p its depth can resolve it.
float depthTolerance(vec3 p) {
    return 0.01 + 0.002 * -p.z;
}

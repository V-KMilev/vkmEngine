/** The per-frame camera block, laid out as CameraUBO (gl_camera.h). */

#include "depth.glsl"

layout(std140, binding = UBO_CAMERA) uniform CameraBlock {
    mat4  view;
    mat4  projection;
    mat4  viewProjection;
    mat4  invView;
    mat4  invProjection;
    mat4  invViewProjection;
    vec4  cameraPosition;  ///< xyz: the world position.
    vec2  viewport;        ///< The render target's size, in pixels.
    float zNear;
    float zFar;
    mat4  viewmodelViewProjection;  ///< What a viewmodel mesh draws through.
    mat4  viewmodelProjection;      ///< The same from view space.
} u_camera;

bool cameraIsPerspective() {
    return u_camera.projection[3][3] == 0.0;
}

/// Whether a window depth lies in the viewmodel's band, the nearest VIEWMODEL_DEPTH_SHARE of the reversed depth. An orthographic camera has none.
bool inViewmodelBand(float depth01) {
    return cameraIsPerspective() && depth01 > NEAR_DEPTH - VIEWMODEL_DEPTH_SHARE;
}

/// A viewmodel's clip position, squashed into that band. An orthographic camera draws it at its own depth.
vec4 intoViewmodelBand(vec4 clip) {
    if (cameraIsPerspective()) clip.z = mix(NEAR_DEPTH * clip.w, clip.z, VIEWMODEL_DEPTH_SHARE);
    return clip;
}

/// The linear view depth of window depth @p depth01, which lies in that band.
float viewmodelViewDepth(float depth01) {
    const float ownDepth = NEAR_DEPTH + (depth01 - NEAR_DEPTH) / VIEWMODEL_DEPTH_SHARE;
    return u_camera.viewmodelProjection[3][2] / (ownDepth + u_camera.viewmodelProjection[2][2]);
}

/// @p worldPos in clip space: through the viewmodel projection squashed into its band when @p viewmodel, else through the camera's.
vec4 clipOnLayer(bool viewmodel, vec4 worldPos) {
    if (!viewmodel) return u_camera.viewProjection * worldPos;
    return intoViewmodelBand(u_camera.viewmodelViewProjection * worldPos);
}

/// The unit vector from @p worldPos toward the viewer: toward the eye in perspective, back along the view axis in orthographic.
vec3 toViewer(vec3 worldPos) {
    return cameraIsPerspective() ? normalize(u_camera.cameraPosition.xyz - worldPos)
                                 : normalize(u_camera.invView[2].xyz);
}

/// The camera's right, up and back in world space.
vec3 cameraRight() {
    return vec3(u_camera.view[0][0], u_camera.view[1][0], u_camera.view[2][0]);
}
vec3 cameraUp() {
    return vec3(u_camera.view[0][1], u_camera.view[1][1], u_camera.view[2][1]);
}
vec3 cameraBack() {
    return vec3(u_camera.view[0][2], u_camera.view[1][2], u_camera.view[2][2]);
}

/// The view-space point on the near plane through screen fraction @p uv: in a perspective view, the ray from the eye through it.
vec3 nearPlaneAt(vec2 uv) {
    return unproject(uv, NEAR_DEPTH, u_camera.invProjection);
}

/// How far the ray through screen fraction @p uv runs per unit of view depth; 1 in an orthographic view.
float rayPerViewDepth(vec2 uv) {
    if (!cameraIsPerspective()) return 1.0;
    vec3 ray = nearPlaneAt(uv);
    return length(ray) / abs(ray.z);
}

/// The view-space point at @p viewDepth on @p ray, a nearPlaneAt. An orthographic ray runs straight down -Z from its near-plane point.
vec3 viewPointOnRay(vec3 ray, float viewDepth) {
    return cameraIsPerspective() ? ray * (viewDepth / -ray.z) : vec3(ray.xy, -viewDepth);
}

float viewDepthOf(vec3 worldPos) {
    return -(u_camera.view * vec4(worldPos, 1.0)).z;
}

/// How wide a pixel is at @p viewDepth, in meters.
float pixelAt(float viewDepth) {
    return 2.0 * (cameraIsPerspective() ? viewDepth : 1.0) / (u_camera.projection[1][1] * u_camera.viewport.y);
}

/// The unit vector from the view-space point @p at toward the viewer.
vec3 viewToViewer(vec3 at) {
    return cameraIsPerspective() ? normalize(-at) : vec3(0.0, 0.0, 1.0);
}

/// Where @p worldPos falls on the screen, 0..1.
vec2 screenUvOf(vec3 worldPos) {
    const vec4 clip = u_camera.viewProjection * vec4(worldPos, 1.0);
    return clip.xy / max(clip.w, 1e-4) * 0.5 + 0.5;
}

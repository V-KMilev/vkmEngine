/** Depth reconstruction and the view's slice mappings. The eye's window depth is reversed and equals clip z / w, a shadow map's is not; NEAR_DEPTH and FAR_DEPTH come from the prelude (GLDepth), and the sky lies at FAR_DEPTH. */

#include "basis.glsl"

/// Whether nothing was drawn at window depth @p depth01.
bool isFarDepth(float depth01) {
    return depth01 <= FAR_DEPTH;
}

/// The nearer and the farther of two window depths.
float nearerDepth(float a, float b) {
    return max(a, b);
}

float fartherDepth(float a, float b) {
    return min(a, b);
}

/// Window depth (0..1) to positive linear view depth, for perspective and orthographic alike.
float linearizeViewDepth(float depth01, mat4 invProjection) {
    float z = invProjection[2][2] * depth01 + invProjection[3][2];
    float w = invProjection[2][3] * depth01 + invProjection[3][3];
    return -z / w;
}

/// The sky's linear view depth: past anything a pass measures, yet finite, so that an average over it stays a number.
const float SKY_DEPTH = 1.0e6;

/// Like linearizeViewDepth, the sky as SKY_DEPTH.
float linearSceneDepth(float depth01, mat4 invProjection) {
    return isFarDepth(depth01) ? SKY_DEPTH : linearizeViewDepth(depth01, invProjection);
}

/// The point at screen fraction @p uv and window depth @p depth01, in the space that the inverse projection @p fromClip leads to.
vec3 unproject(vec2 uv, float depth01, mat4 fromClip) {
    vec4 p = fromClip * vec4(uv * 2.0 - 1.0, depth01, 1.0);
    return p.xyz / p.w;
}

/// Exponential slice coordinate to positive linear view depth (slice + 0.5 for a center, slice + 1 for the far bound). What fills a grid of slices and what reads it both slice by this pair, the clusters as far as the far plane and the froxels as far as the fog.
float sliceToViewDepth(float slice, float zNear, float zFar, float numSlices) {
    return zNear * pow(zFar / zNear, slice / numSlices);
}

/// Positive linear view depth to a continuous slice coordinate, guarded at the near plane.
float viewDepthToSlice(float viewDepth, float zNear, float zFar, float numSlices) {
    return log(max(viewDepth, zNear) / zNear) / log(zFar / zNear) * numSlices;
}

/// The same pair for the slices of the froxel fog.
float fogSliceToViewDepth(float slice) {
    return sliceToViewDepth(slice, FOG_FIRST, FOG_REACH, float(FOG_SLICES));
}

float viewDepthToFogSlice(float viewDepth) {
    return viewDepthToSlice(viewDepth, FOG_FIRST, FOG_REACH, float(FOG_SLICES));
}

/// Aerial-perspective slice coordinate (slice + 0.5 for a center) to positive linear view depth, squared over @p reach (Hillaire 2020).
float aerialSliceToViewDepth(float slice, float numSlices, float reach) {
    float w = slice / numSlices;
    return reach * w * w;
}

/// The inverse of aerialSliceToViewDepth.
float viewDepthToAerialSlice(float viewDepth, float numSlices, float reach) {
    return sqrt(max(viewDepth, 0.0) / reach) * numSlices;
}

/// The window depth a perspective shadow map stores at a distance along its axis.
float perspectiveDepth(float nearPlane, float farPlane, float axis) {
    return farPlane / (farPlane - nearPlane) * (1.0 - nearPlane / axis);
}

/// The inverse of perspectiveDepth.
float perspectiveAxis(float nearPlane, float farPlane, float depth) {
    return nearPlane * farPlane / (farPlane - depth * (farPlane - nearPlane));
}

/// d(NDC z)/d(NDC xy) of the receiver's plane through @p at facing @p N, in a map drawn through @p viewProj, from two points of the plane @p eps meters off. Zero where the map sees the plane edge on.
vec2 receiverSlopeNDC(mat4 viewProj, vec3 at, vec3 N, float eps) {
    vec3 T, B;
    basisAcross(N, T, B);
    const vec4 a  = viewProj * vec4(at, 1.0);
    const vec4 b  = viewProj * vec4(at + T * eps, 1.0);
    const vec4 c  = viewProj * vec4(at + B * eps, 1.0);
    const vec3 pa = a.xyz / a.w;
    const vec3 pb = b.xyz / b.w;
    const vec3 pc = c.xyz / c.w;
    const mat2 J  = mat2(pb.xy - pa.xy, pc.xy - pa.xy);
    if (abs(determinant(J)) < 1e-10) return vec2(0.0);
    return inverse(transpose(J)) * vec2(pb.z - pa.z, pc.z - pa.z);
}

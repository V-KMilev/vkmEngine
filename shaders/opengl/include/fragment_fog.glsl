/** The fog of the fragment being shaded, apart from fog.glsl, as a vertex shader that reads the fog has no gl_FragCoord. */

#include "fog.glsl"

/// Air and fog in front of the fragment being shaded.
vec4 fragmentFog(float covered) {
    return fogAt(
        gl_FragCoord.xy / u_camera.viewport,
        linearizeViewDepth(gl_FragCoord.z, u_camera.invProjection),
        covered
    );
}

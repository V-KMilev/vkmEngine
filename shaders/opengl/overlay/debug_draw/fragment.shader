/** Debug lines, fragment stage: each pixel's distance to the segment gives a smooth, round-ended line, and the line's depth at its nearest point is tested against the scene's. A hidden line draws as its mode says: a faint dotted ghost, nothing, or full on top. Display colors, over the tonemapped frame. */
flat in vec2  vA;
flat in vec2  vB;
flat in vec2  vDepth;
flat in float vHalfWidth;
flat in float vThin;
flat in vec4  vColor;
flat in uint  vFlags;

out vec4 FragColor;

layout(binding = POST_SLOT_SCENE_DEPTH) uniform sampler2D u_sceneDepth;  ///< The geometry target's depth.

#include "camera.glsl"
#include "depth.glsl"

uniform vec2  u_targetSize;    ///< The pixels drawn into.
uniform vec2  u_targetOrigin;  ///< Where they start in the framebuffer.

const float DEPTH_SLACK  = 2.0e-3;  ///< Relative, so that a line on a surface is seen.
const float SLOPE_SLACK  = 0.05;    ///< The most a steep surface's slope adds to it, relative.
const float GHOST_ALPHA  = 0.35;    ///< A hidden line's dots, against its color.
const float GHOST_PERIOD = 7.0;     ///< Pixels from one dot to the next, at the thinnest.

float sceneDepthAt(ivec2 texel) {
    return linearSceneDepth(texelFetch(u_sceneDepth, texel, 0).r, u_camera.invProjection);
}

void main() {
    vec2  p      = gl_FragCoord.xy - u_targetOrigin;
    vec2  ab     = vB - vA;
    float span2  = dot(ab, ab);
    float t      = span2 > 1e-6 ? clamp(dot(p - vA, ab) / span2, 0.0, 1.0) : 0.0;
    float across = length(p - (vA + ab * t));

    // In perspective, 1/depth runs straight across the screen.
    float depth = cameraIsPerspective()
        ? 1.0 / mix(1.0 / vDepth.x, 1.0 / vDepth.y, t)
        : mix(vDepth.x, vDepth.y, t);
    ivec2 texel = ivec2(p / u_targetSize * u_camera.viewport);
    float scene = sceneDepthAt(texel);
    // A line in a crease sits behind the surface a texel off it, by that surface's slope. The slope is read from the texels beside this one, because at a low render scale neighboring pixels share a texel and their derivative is 0.
    ivec2 last  = ivec2(u_camera.viewport) - 1;
    ivec2 aside = ivec2(texel.x < last.x ? 1 : -1, texel.y < last.y ? 1 : -1);
    float slope = abs(sceneDepthAt(texel + ivec2(aside.x, 0)) - scene) + abs(sceneDepthAt(texel + ivec2(0, aside.y)) - scene);
    float slack = scene * DEPTH_SLACK + min(slope, scene * SLOPE_SLACK);

    float alpha = vColor.a * vThin * clamp(vHalfWidth + 0.5 - across, 0.0, 1.0);

    uint mode = vFlags & 3u;
    if (mode != DEBUG_ON_TOP && depth > scene + slack) {
        if (mode == DEBUG_GHOSTED) {
            // Faint round dots down the line, one on its start.
            float period = max(GHOST_PERIOD, vHalfWidth * 4.0);
            float along  = mod(t * sqrt(span2) + period * 0.5, period) - period * 0.5;
            float dotRadius = max(vHalfWidth, 1.0);
            float coverage  = clamp(dotRadius + 0.5 - length(vec2(along, across)), 0.0, 1.0);
            alpha = vColor.a * vThin * GHOST_ALPHA * coverage;
        } else {
            alpha = 0.0;
        }
    }

    if (alpha <= 0.0) discard;
    FragColor = vec4(vColor.rgb, alpha);
}
